#include "mp_yaml.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#include "esp_err.h"
#include "mp_mem.h"

/*
 * Line oriented recursive descent over the YAML subset documented in
 * mp_yaml.h. All nodes, keys and scalar copies live in arena chunks that are
 * released together by mp_yaml_free().
 */

typedef struct yaml_chunk {
    struct yaml_chunk *next;
    size_t cap;
    size_t used;
    unsigned char data[];
} yaml_chunk_t;

struct mp_yaml_doc {
    yaml_chunk_t *chunks;
    mp_yaml_node *root;
};

typedef struct {
    int start; /* offset of the first character of the line */
    int len;   /* length without the newline */
    int number;
} line_t;

typedef struct {
    mp_yaml_doc *doc;
    mp_yaml_error_t *err;
    bool failed;
    const char *text;
    int text_len;
    line_t *lines;
    int line_count;
    int line_index;
} parser_t;

/* ------------------------------------------------------------------ */
/* Arena                                                               */
/* ------------------------------------------------------------------ */

static void *arena_alloc(mp_yaml_doc *doc, size_t size)
{
    size = (size + 7u) & ~(size_t)7u;
    if (size == 0) {
        size = 8;
    }
    yaml_chunk_t *chunk = doc->chunks;
    if (chunk == NULL || chunk->cap - chunk->used < size) {
        size_t cap = 4096;
        if (cap < size) {
            cap = size;
        }
        chunk = mp_calloc(1, sizeof(*chunk) + cap);
        if (chunk == NULL) {
            return NULL;
        }
        chunk->cap = cap;
        chunk->next = doc->chunks;
        doc->chunks = chunk;
    }
    void *out = chunk->data + chunk->used;
    chunk->used += size;
    return out;
}

static char *arena_strndup(mp_yaml_doc *doc, const char *text, size_t len)
{
    char *copy = arena_alloc(doc, len + 1);
    if (copy == NULL) {
        return NULL;
    }
    if (len > 0) {
        memcpy(copy, text, len);
    }
    copy[len] = '\0';
    return copy;
}

static bool arena_push(mp_yaml_doc *doc, void **array, size_t *count, size_t *cap,
                       size_t elem_size, const void *elem)
{
    if (*count == *cap) {
        size_t want = *cap == 0 ? 4 : *cap * 2;
        void *grown = arena_alloc(doc, want * elem_size);
        if (grown == NULL) {
            return false;
        }
        if (*count > 0) {
            memcpy(grown, *array, *count * elem_size);
        }
        *array = grown;
        *cap = want;
    }
    memcpy((unsigned char *)*array + (*count) * elem_size, elem, elem_size);
    (*count)++;
    return true;
}

/* ------------------------------------------------------------------ */
/* Diagnostics                                                         */
/* ------------------------------------------------------------------ */

static void fail(parser_t *p, int line, int col, const char *fmt, ...)
{
    if (p->failed) {
        return;
    }
    p->failed = true;
    if (p->err == NULL) {
        return;
    }
    p->err->line = line;
    p->err->col = col;
    va_list args;
    va_start(args, fmt);
    vsnprintf(p->err->message, sizeof(p->err->message), fmt, args);
    va_end(args);
}

/* ------------------------------------------------------------------ */
/* Lines                                                               */
/* ------------------------------------------------------------------ */

static const char *line_text(const parser_t *p, int index)
{
    return p->text + p->lines[index].start;
}

static const char *line_end(const parser_t *p, int index)
{
    return p->text + p->lines[index].start + p->lines[index].len;
}

static bool line_blank(const parser_t *p, int index)
{
    const char *cur = line_text(p, index);
    const char *end = line_end(p, index);
    while (cur < end && (*cur == ' ' || *cur == '\t')) {
        cur++;
    }
    return cur == end || *cur == '#';
}

/* Indentation in spaces; fails on a tab in the indentation. */
static int line_indent(parser_t *p, int index)
{
    const char *cur = line_text(p, index);
    const char *end = line_end(p, index);
    int indent = 0;
    while (cur < end && (*cur == ' ' || *cur == '\t')) {
        if (*cur == '\t') {
            fail(p, p->lines[index].number, indent + 1, "tab indentation is not allowed");
            return indent;
        }
        indent++;
        cur++;
    }
    return indent;
}

static void skip_blank(parser_t *p)
{
    while (p->line_index < p->line_count && line_blank(p, p->line_index)) {
        p->line_index++;
    }
}

static int next_content_indent(parser_t *p)
{
    int save = p->line_index;
    skip_blank(p);
    int result = -1;
    if (p->line_index < p->line_count) {
        result = line_indent(p, p->line_index);
    }
    p->line_index = save;
    return result;
}

/* ------------------------------------------------------------------ */
/* Scalars and flow collections                                        */
/* ------------------------------------------------------------------ */

static bool is_space(char c)
{
    return c == ' ' || c == '\t';
}

static bool at_comment(const char *cur, const char *end, const char *start)
{
    /* '#' starts a comment only at the beginning or after a space. */
    if (cur >= end || *cur != '#') {
        return false;
    }
    return cur == start || is_space(cur[-1]);
}

static const char *skip_spaces(const char *cur, const char *end)
{
    while (cur < end && is_space(*cur)) {
        cur++;
    }
    return cur;
}

static int utf8_encode(uint32_t cp, char out[4])
{
    if (cp < 0x80) {
        out[0] = (char)cp;
        return 1;
    }
    if (cp < 0x800) {
        out[0] = (char)(0xC0 | (cp >> 6));
        out[1] = (char)(0x80 | (cp & 0x3F));
        return 2;
    }
    if (cp < 0x10000) {
        out[0] = (char)(0xE0 | (cp >> 12));
        out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (char)(0x80 | (cp & 0x3F));
        return 3;
    }
    out[0] = (char)(0xF0 | (cp >> 18));
    out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    out[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
    out[3] = (char)(0x80 | (cp & 0x3F));
    return 4;
}

static int hex_digit(char c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

static char *parse_quoted(parser_t *p, const char **cursor, const char *end, int line, int col)
{
    const char *cur = *cursor;
    char quote = *cur++;
    size_t cap = 32;
    char *buf = mp_malloc(cap);
    size_t used = 0;
    if (buf == NULL) {
        fail(p, line, col, "out of memory");
        return NULL;
    }
    while (cur < end) {
        char c = *cur;
        if (c == quote) {
            if (quote == '\'' && cur + 1 < end && cur[1] == '\'') {
                c = '\'';
                cur += 2;
            } else {
                cur++;
                buf[used] = '\0';
                *cursor = cur;
                return buf;
            }
        } else if (c == '\\' && quote == '"') {
            cur++;
            if (cur >= end) {
                break;
            }
            char esc = *cur++;
            char tmp[4];
            int n = 0;
            switch (esc) {
            case '"': tmp[0] = '"'; n = 1; break;
            case '\\': tmp[0] = '\\'; n = 1; break;
            case '/': tmp[0] = '/'; n = 1; break;
            case 'b': tmp[0] = '\b'; n = 1; break;
            case 'f': tmp[0] = '\f'; n = 1; break;
            case 'n': tmp[0] = '\n'; n = 1; break;
            case 'r': tmp[0] = '\r'; n = 1; break;
            case 't': tmp[0] = '\t'; n = 1; break;
            case '0': tmp[0] = '\0'; n = 1; break;
            case 'x':
            case 'u':
            case 'U': {
                int digits = esc == 'x' ? 2 : (esc == 'u' ? 4 : 8);
                uint32_t cp = 0;
                for (int i = 0; i < digits; i++) {
                    if (cur >= end || hex_digit(*cur) < 0) {
                        free(buf);
                        fail(p, line, col, "invalid \\%c escape", esc);
                        return NULL;
                    }
                    cp = (cp << 4) | (uint32_t)hex_digit(*cur++);
                }
                if (cp > 0x10FFFF) {
                    free(buf);
                    fail(p, line, col, "invalid Unicode escape");
                    return NULL;
                }
                n = utf8_encode(cp, tmp);
                break;
            }
            default:
                free(buf);
                fail(p, line, col, "unsupported escape '\\%c'", esc);
                return NULL;
            }
            if (used + (size_t)n + 1 > cap) {
                size_t want = (used + (size_t)n + 1) * 2;
                char *grown = mp_realloc(buf, want);
                if (grown == NULL) {
                    free(buf);
                    fail(p, line, col, "out of memory");
                    return NULL;
                }
                buf = grown;
                cap = want;
            }
            memcpy(buf + used, tmp, (size_t)n);
            used += (size_t)n;
            continue;
        } else {
            cur++;
        }
        if (used + 2 > cap) {
            size_t want = cap * 2;
            char *grown = mp_realloc(buf, want);
            if (grown == NULL) {
                free(buf);
                fail(p, line, col, "out of memory");
                return NULL;
            }
            buf = grown;
            cap = want;
        }
        buf[used++] = c;
    }
    free(buf);
    fail(p, line, col, "unterminated quoted scalar");
    return NULL;
}

static mp_yaml_node *node_new(parser_t *p, mp_yaml_type_t type, int line, int col)
{
    mp_yaml_node *node = arena_alloc(p->doc, sizeof(*node));
    if (node == NULL) {
        fail(p, line, col, "out of memory");
        return NULL;
    }
    node->type = type;
    node->line = line;
    node->col = col;
    return node;
}

static bool reject_special(parser_t *p, const char *cur, const char *end, int line, int col)
{
    if (cur >= end) {
        return false;
    }
    switch (*cur) {
    case '&':
    case '*':
    case '!':
        fail(p, line, col, "YAML anchors, aliases and tags are not supported ('%c')", *cur);
        return true;
    case '|':
    case '>':
        fail(p, line, col, "block scalars are not supported");
        return true;
    case '%':
        fail(p, line, col, "YAML directives are not supported");
        return true;
    case '?':
        fail(p, line, col, "explicit mapping keys are not supported");
        return true;
    default:
        return false;
    }
}

static mp_yaml_node *parse_inline(parser_t *p, const char **cursor, const char *end,
                                 int line, int col_base, bool is_key, bool in_flow);

static mp_yaml_node *parse_flow_seq(parser_t *p, const char **cursor, const char *end,
                                    int line, int col_base)
{
    const char *cur = (*cursor) + 1;
    mp_yaml_node *node = node_new(p, MP_YAML_SEQ, line, col_base);
    if (node == NULL) {
        return NULL;
    }
    size_t cap = 0;
    for (;;) {
        cur = skip_spaces(cur, end);
        int col = col_base + (int)(cur - *cursor);
        if (cur >= end) {
            fail(p, line, col, "unterminated flow sequence");
            return NULL;
        }
        if (*cur == ']') {
            *cursor = cur + 1;
            return node;
        }
        if (at_comment(cur, end, cur)) {
            fail(p, line, col, "unterminated flow sequence");
            return NULL;
        }
        const char *item_start = cur;
        mp_yaml_node *item = parse_inline(p, &cur, end, line, col, false, true);
        if (item == NULL) {
            return NULL;
        }
        item->col = col_base + (int)(item_start - *cursor);
        if (!arena_push(p->doc, (void **)&node->items, &node->count, &cap,
                        sizeof(*node->items), &item)) {
            fail(p, line, col, "out of memory");
            return NULL;
        }
        cur = skip_spaces(cur, end);
        if (cur < end && *cur == ',') {
            cur++;
            continue;
        }
        if (cur < end && *cur == ']') {
            *cursor = cur + 1;
            return node;
        }
        fail(p, line, col_base + (int)(cur - *cursor), "expected ',' or ']'");
        return NULL;
    }
}

static mp_yaml_node *parse_flow_map(parser_t *p, const char **cursor, const char *end,
                                    int line, int col_base)
{
    const char *flow_start = *cursor;
    const char *cur = flow_start + 1;
    mp_yaml_node *node = node_new(p, MP_YAML_MAP, line, col_base);
    if (node == NULL) {
        return NULL;
    }
    size_t cap = 0;
    for (;;) {
        cur = skip_spaces(cur, end);
        int col = col_base + (int)(cur - flow_start);
        if (cur >= end) {
            fail(p, line, col, "unterminated flow mapping");
            return NULL;
        }
        if (*cur == '}') {
            *cursor = cur + 1;
            return node;
        }
        const char *key_start = cur;
        char *key = NULL;
        if (*cur == '"' || *cur == '\'') {
            key = parse_quoted(p, &cur, end, line, col);
            if (key == NULL) {
                return NULL;
            }
        } else {
            if (reject_special(p, cur, end, line, col)) {
                return NULL;
            }
            while (cur < end && *cur != ':' && *cur != ',' && *cur != '}' && *cur != '[' &&
                   *cur != '{' && !at_comment(cur, end, key_start)) {
                cur++;
            }
            const char *stop = cur;
            while (stop > key_start && is_space(stop[-1])) {
                stop--;
            }
            if (stop == key_start) {
                fail(p, line, col, "empty mapping key");
                return NULL;
            }
            key = arena_strndup(p->doc, key_start, (size_t)(stop - key_start));
            if (key == NULL) {
                fail(p, line, col, "out of memory");
                return NULL;
            }
        }
        cur = skip_spaces(cur, end);
        if (cur >= end || *cur != ':') {
            fail(p, line, col_base + (int)(cur - flow_start), "expected ':' after mapping key");
            return NULL;
        }
        cur++;
        cur = skip_spaces(cur, end);
        int value_col = col_base + (int)(cur - flow_start);
        mp_yaml_node *value = NULL;
        if (cur >= end || *cur == ',' || *cur == '}') {
            value = node_new(p, MP_YAML_NULL, line, value_col);
            if (value == NULL) {
                return NULL;
            }
        } else {
            value = parse_inline(p, &cur, end, line, value_col, false, true);
            if (value == NULL) {
                return NULL;
            }
        }
        for (size_t i = 0; i < node->count; i++) {
            if (strcmp(node->pairs[i].key, key) == 0) {
                fail(p, line, col, "duplicate key '%s'", key);
                return NULL;
            }
        }
        mp_yaml_pair_t pair = { .key = key, .value = value, .line = line, .col = col };
        if (!arena_push(p->doc, (void **)&node->pairs, &node->count, &cap,
                        sizeof(*node->pairs), &pair)) {
            fail(p, line, col, "out of memory");
            return NULL;
        }
        cur = skip_spaces(cur, end);
        if (cur < end && *cur == ',') {
            cur++;
            continue;
        }
        if (cur < end && *cur == '}') {
            *cursor = cur + 1;
            return node;
        }
        fail(p, line, col_base + (int)(cur - flow_start), "expected ',' or '}'");
        return NULL;
    }
}

static mp_yaml_node *parse_inline(parser_t *p, const char **cursor, const char *end,
                                 int line, int col_base, bool is_key, bool in_flow)
{
    const char *flow_start = *cursor;
    const char *cur = skip_spaces(*cursor, end);
    int col = col_base + (int)(cur - flow_start);
    if (cur >= end) {
        return node_new(p, MP_YAML_NULL, line, col);
    }
    if (*cur == '[') {
        return parse_flow_seq(p, cursor, end, line, col);
    }
    if (*cur == '{') {
        return parse_flow_map(p, cursor, end, line, col);
    }
    if (*cur == '"' || *cur == '\'') {
        char *text = parse_quoted(p, &cur, end, line, col);
        if (text == NULL) {
            return NULL;
        }
        mp_yaml_node *node = node_new(p, MP_YAML_SCALAR, line, col);
        if (node == NULL) {
            free(text);
            return NULL;
        }
        size_t len = strlen(text);
        node->scalar = arena_strndup(p->doc, text, len);
        free(text);
        if (node->scalar == NULL) {
            fail(p, line, col, "out of memory");
            return NULL;
        }
        node->scalar_len = len;
        node->quoted = true;
        *cursor = cur;
        return node;
    }
    if (reject_special(p, cur, end, line, col)) {
        return NULL;
    }
    const char *start = cur;
    while (cur < end) {
        if (is_key && *cur == ':') {
            break;
        }
        if (in_flow &&
            (*cur == ',' || *cur == ']' || *cur == '}' || *cur == '[' || *cur == '{')) {
            break;
        }
        if (at_comment(cur, end, start)) {
            break;
        }
        cur++;
    }
    const char *stop = cur;
    while (stop > start && is_space(stop[-1])) {
        stop--;
    }
    mp_yaml_node *node = node_new(p, MP_YAML_SCALAR, line, col);
    if (node == NULL) {
        return NULL;
    }
    node->scalar = arena_strndup(p->doc, start, (size_t)(stop - start));
    if (node->scalar == NULL) {
        fail(p, line, col, "out of memory");
        return NULL;
    }
    node->scalar_len = (size_t)(stop - start);
    node->quoted = false;
    *cursor = cur;
    return node;
}

/* Finds a top-level ':' in a line fragment, ignoring quoted text and flow
 * collection contents. Returns the pointer or NULL. */
static const char *find_entry_colon(const char *cur, const char *end)
{
    int depth = 0;
    while (cur < end) {
        char c = *cur;
        if (c == '"' || c == '\'') {
            char quote = c;
            cur++;
            while (cur < end) {
                if (*cur == '\\' && quote == '"') {
                    cur += 2;
                    continue;
                }
                if (*cur == quote) {
                    cur++;
                    break;
                }
                cur++;
            }
            continue;
        }
        if (c == '#') {
            /* A '#' starts a comment only after whitespace. */
            if (cur[-1] == ' ' || cur[-1] == '	') {
                return NULL;
            }
        }
        if (c == '[' || c == '{') {
            depth++;
        } else if (c == ']' || c == '}') {
            depth--;
        } else if (c == ':' && depth == 0) {
            return cur;
        }
        cur++;
    }
    return NULL;
}

/* ------------------------------------------------------------------ */
/* Block nodes                                                         */
/* ------------------------------------------------------------------ */

static mp_yaml_node *parse_block(parser_t *p, int indent);

static bool parse_map_entry(parser_t *p, int line_index, int offset, int entry_indent,
                            mp_yaml_pair_t *out)
{
    const char *line_start = line_text(p, line_index);
    const char *end = line_end(p, line_index);
    const char *cur = line_start + offset;
    int line_no = p->lines[line_index].number;
    int col = offset + 1;

    char *key = NULL;
    if (cur < end && (*cur == '"' || *cur == '\'')) {
        key = parse_quoted(p, &cur, end, line_no, col);
        if (key == NULL) {
            return false;
        }
        cur = skip_spaces(cur, end);
        if (cur >= end || *cur != ':') {
            free(key);
            fail(p, line_no, col, "expected ':' after mapping key");
            return false;
        }
    } else {
        if (reject_special(p, cur, end, line_no, col)) {
            return false;
        }
        const char *key_start = cur;
        while (cur < end && *cur != ':') {
            if (*cur == '#' && at_comment(cur, end, key_start)) {
                fail(p, line_no, col, "expected ':' after mapping key");
                return false;
            }
            if (*cur == '[' || *cur == ']' || *cur == '{' || *cur == '}') {
                fail(p, line_no, (int)(cur - line_start) + 1, "malformed mapping key");
                return false;
            }
            cur++;
        }
        const char *stop = cur;
        while (stop > key_start && is_space(stop[-1])) {
            stop--;
        }
        if (stop == key_start) {
            fail(p, line_no, col, "empty mapping key");
            return false;
        }
        key = arena_strndup(p->doc, key_start, (size_t)(stop - key_start));
        if (key == NULL) {
            fail(p, line_no, col, "out of memory");
            return false;
        }
    }
    cur++; /* skip ':' */
    cur = skip_spaces(cur, end);
    mp_yaml_node *value = NULL;
    if (cur >= end || at_comment(cur, end, cur)) {
        /* Nested block or null. */
        int save = p->line_index;
        p->line_index = line_index + 1;
        int next_indent = next_content_indent(p);
        p->line_index = save;
        if (next_indent > entry_indent) {
            p->line_index = line_index + 1;
            value = parse_block(p, next_indent);
            if (value == NULL || p->failed) {
                return false;
            }
            /* parse_block advanced past the nested block; the caller must not
             * advance again for this entry. */
            out->key = key;
            out->value = value;
            out->line = line_no;
            out->col = col;
            return true;
        }
        value = node_new(p, MP_YAML_NULL, line_no, col);
        if (value == NULL) {
            return false;
        }
    } else {
        const char *value_start = cur;
        value = parse_inline(p, &cur, end, line_no, (int)(value_start - line_start) + 1, false, false);
        if (value == NULL) {
            return false;
        }
        if (!(cur >= end || at_comment(cur, end, cur))) {
            fail(p, line_no, (int)(cur - line_start) + 1, "unexpected text after value");
            return false;
        }
    }
    out->key = key;
    out->value = value;
    out->line = line_no;
    out->col = col;
    return true;
}

static mp_yaml_node *parse_block_map(parser_t *p, int indent)
{
    int first = p->line_index;
    mp_yaml_node *node = node_new(p, MP_YAML_MAP, p->lines[first].number, indent + 1);
    if (node == NULL) {
        return NULL;
    }
    size_t cap = 0;
    for (;;) {
        skip_blank(p);
        if (p->line_index >= p->line_count) {
            break;
        }
        int index = p->line_index;
        int ind = line_indent(p, index);
        if (p->failed) {
            return NULL;
        }
        if (ind < indent) {
            break;
        }
        if (ind > indent) {
            fail(p, p->lines[index].number, ind + 1, "unexpected indentation");
            return NULL;
        }
        const char *content = line_text(p, index) + ind;
        if (*content == '-') {
            fail(p, p->lines[index].number, ind + 1,
                 "sequence item where a mapping key was expected");
            return NULL;
        }
        mp_yaml_pair_t pair;
        if (!parse_map_entry(p, index, ind, indent, &pair)) {
            return NULL;
        }
        for (size_t i = 0; i < node->count; i++) {
            if (strcmp(node->pairs[i].key, pair.key) == 0) {
                fail(p, pair.line, pair.col, "duplicate key '%s'", pair.key);
                return NULL;
            }
        }
        if (!arena_push(p->doc, (void **)&node->pairs, &node->count, &cap,
                        sizeof(*node->pairs), &pair)) {
            fail(p, p->lines[index].number, ind + 1, "out of memory");
            return NULL;
        }
        /* A nested block already moved the cursor; a scalar entry did not. */
        if (p->line_index == index) {
            p->line_index = index + 1;
        }
    }
    return node;
}

static mp_yaml_node *parse_block_seq(parser_t *p, int indent)
{
    int first = p->line_index;
    mp_yaml_node *node = node_new(p, MP_YAML_SEQ, p->lines[first].number, indent + 1);
    if (node == NULL) {
        return NULL;
    }
    size_t cap = 0;
    for (;;) {
        skip_blank(p);
        if (p->line_index >= p->line_count) {
            break;
        }
        int index = p->line_index;
        int ind = line_indent(p, index);
        if (p->failed) {
            return NULL;
        }
        if (ind < indent) {
            break;
        }
        if (ind > indent) {
            fail(p, p->lines[index].number, ind + 1, "unexpected indentation");
            return NULL;
        }
        const char *line_start = line_text(p, index);
        const char *end = line_end(p, index);
        const char *content = line_start + ind;
        if (*content != '-' || (content + 1 < end && content[1] != ' ')) {
            fail(p, p->lines[index].number, ind + 1, "expected a sequence item ('- ')");
            return NULL;
        }
        const char *item_start = skip_spaces(content + 1, end);
        int item_col = (int)(item_start - line_start) + 1;
        mp_yaml_node *item = NULL;
        if (item_start >= end || at_comment(item_start, end, item_start)) {
            int next_indent = -1;
            p->line_index = index + 1;
            next_indent = next_content_indent(p);
            if (next_indent > indent) {
                item = parse_block(p, next_indent);
                if (item == NULL || p->failed) {
                    return NULL;
                }
            } else {
                p->line_index = index + 1;
                item = node_new(p, MP_YAML_NULL, p->lines[index].number, item_col);
                if (item == NULL) {
                    return NULL;
                }
            }
        } else if (*item_start == '[' || *item_start == '{' || *item_start == '"' ||
                   *item_start == '\'') {
            const char *cur = item_start;
            item = parse_inline(p, &cur, end, p->lines[index].number, item_col, false, false);
            if (item == NULL) {
                return NULL;
            }
            if (!(cur >= end || at_comment(cur, end, cur))) {
                fail(p, p->lines[index].number, (int)(cur - line_start) + 1,
                     "unexpected text after sequence item");
                return NULL;
            }
            p->line_index = index + 1;
        } else if (reject_special(p, item_start, end, p->lines[index].number, item_col)) {
            return NULL;
        } else {
            const char *colon = find_entry_colon(item_start, end);
            if (colon != NULL) {
                /* Mapping that starts on the dash line. Its first entry sits
                 * at item_start; continuation entries align with the first
                 * key of the next content line, which must be deeper than the
                 * dash. */
                mp_yaml_node *map = node_new(p, MP_YAML_MAP, p->lines[index].number, item_col);
                if (map == NULL) {
                    return NULL;
                }
                size_t map_cap = 0;
                mp_yaml_pair_t pair;
                if (!parse_map_entry(p, index, (int)(item_start - line_start), ind + 1, &pair)) {
                    return NULL;
                }
                if (!arena_push(p->doc, (void **)&map->pairs, &map->count, &map_cap,
                                sizeof(*map->pairs), &pair)) {
                    fail(p, p->lines[index].number, item_col, "out of memory");
                    return NULL;
                }
                if (p->line_index == index) {
                    p->line_index = index + 1;
                }
                /* Continuation entries of the same mapping. */
                int cont_indent = -1;
                for (;;) {
                    int save = p->line_index;
                    skip_blank(p);
                    if (p->line_index >= p->line_count) {
                        break;
                    }
                    int cont_ind = line_indent(p, p->line_index);
                    if (p->failed) {
                        return NULL;
                    }
                    if (cont_ind <= indent) {
                        break;
                    }
                    if (cont_indent < 0) {
                        cont_indent = cont_ind;
                    }
                    if (cont_ind != cont_indent) {
                        fail(p, p->lines[p->line_index].number, cont_ind + 1,
                             "mapping entries of one sequence item must align");
                        return NULL;
                    }
                    int cont_index = p->line_index;
                    const char *cont_content = line_text(p, cont_index) + cont_ind;
                    if (*cont_content == '-') {
                        fail(p, p->lines[cont_index].number, cont_ind + 1,
                             "sequence item inside a mapping item is not supported");
                        return NULL;
                    }
                    mp_yaml_pair_t cont_pair;
                    if (!parse_map_entry(p, cont_index, cont_ind, cont_ind, &cont_pair)) {
                        return NULL;
                    }
                    for (size_t i = 0; i < map->count; i++) {
                        if (strcmp(map->pairs[i].key, cont_pair.key) == 0) {
                            fail(p, cont_pair.line, cont_pair.col, "duplicate key '%s'",
                                 cont_pair.key);
                            return NULL;
                        }
                    }
                    if (!arena_push(p->doc, (void **)&map->pairs, &map->count, &map_cap,
                                    sizeof(*map->pairs), &cont_pair)) {
                        fail(p, p->lines[cont_index].number, cont_ind + 1, "out of memory");
                        return NULL;
                    }
                    if (p->line_index == cont_index) {
                        p->line_index = cont_index + 1;
                    }
                    (void)save;
                }
                item = map;
            } else {
                const char *cur = item_start;
                item = parse_inline(p, &cur, end, p->lines[index].number, item_col, false, false);
                if (item == NULL) {
                    return NULL;
                }
                if (!(cur >= end || at_comment(cur, end, cur))) {
                    fail(p, p->lines[index].number, (int)(cur - line_start) + 1,
                         "unexpected text after sequence item");
                    return NULL;
                }
                p->line_index = index + 1;
            }
        }
        if (!arena_push(p->doc, (void **)&node->items, &node->count, &cap,
                        sizeof(*node->items), &item)) {
            fail(p, p->lines[index].number, ind + 1, "out of memory");
            return NULL;
        }
    }
    return node;
}

static mp_yaml_node *parse_block(parser_t *p, int indent)
{
    skip_blank(p);
    if (p->line_index >= p->line_count) {
        return NULL;
    }
    int index = p->line_index;
    const char *line_start = line_text(p, index);
    const char *end = line_end(p, index);
    const char *content = line_start + indent;
    if (content < end && *content == '-' && (content + 1 >= end || content[1] == ' ')) {
        return parse_block_seq(p, indent);
    }
    return parse_block_map(p, indent);
}

/* ------------------------------------------------------------------ */
/* Public API                                                          */
/* ------------------------------------------------------------------ */

esp_err_t mp_yaml_parse(const char *text, size_t len, mp_yaml_doc **out, mp_yaml_error_t *err)
{
    if (out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    *out = NULL;
    if (err != NULL) {
        memset(err, 0, sizeof(*err));
    }
    if (text == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (len >= 3 && (unsigned char)text[0] == 0xEF && (unsigned char)text[1] == 0xBB &&
        (unsigned char)text[2] == 0xBF) {
        text += 3;
        len -= 3;
    }

    mp_yaml_doc *doc = mp_calloc(1, sizeof(*doc));
    if (doc == NULL) {
        return ESP_ERR_NO_MEM;
    }
    parser_t parser = { .doc = doc, .err = err };
    char *copy = mp_malloc(len + 1);
    if (copy == NULL) {
        mp_yaml_free(doc);
        return ESP_ERR_NO_MEM;
    }
    size_t used = 0;
    for (size_t i = 0; i < len; i++) {
        if (text[i] == '\r') {
            if (i + 1 < len && text[i + 1] == '\n') {
                continue;
            }
            copy[used++] = '\n';
        } else {
            copy[used++] = text[i];
        }
    }
    copy[used] = '\0';
    parser.text = copy;
    parser.text_len = (int)used;

    int line_cap = 32;
    parser.lines = mp_malloc((size_t)line_cap * sizeof(*parser.lines));
    if (parser.lines == NULL) {
        free(copy);
        mp_yaml_free(doc);
        return ESP_ERR_NO_MEM;
    }
    int pos = 0;
    int number = 1;
    while (pos <= parser.text_len) {
        if (parser.line_count == line_cap) {
            line_cap *= 2;
            line_t *grown = mp_realloc(parser.lines, (size_t)line_cap * sizeof(*parser.lines));
            if (grown == NULL) {
                free(copy);
                free(parser.lines);
                mp_yaml_free(doc);
                return ESP_ERR_NO_MEM;
            }
            parser.lines = grown;
        }
        int start = pos;
        while (pos < parser.text_len && copy[pos] != '\n') {
            pos++;
        }
        parser.lines[parser.line_count++] = (line_t){
            .start = start,
            .len = pos - start,
            .number = number++,
        };
        if (pos >= parser.text_len) {
            break;
        }
        pos++;
    }

    /* Document markers and directives are not part of the subset. */
    for (int i = 0; i < parser.line_count && !parser.failed; i++) {
        int ind = line_indent(&parser, i);
        if (parser.failed) {
            break;
        }
        const char *content = line_text(&parser, i) + ind;
        const char *end = line_end(&parser, i);
        if (content >= end) {
            continue;
        }
        if (end - content >= 3 && strncmp(content, "---", 3) == 0 &&
            (end - content == 3 || content[3] == ' ')) {
            fail(&parser, parser.lines[i].number, ind + 1, "multiple documents are not supported");
        } else if (end - content >= 3 && strncmp(content, "...", 3) == 0 &&
                   (end - content == 3 || content[3] == ' ')) {
            fail(&parser, parser.lines[i].number, ind + 1,
                 "document end markers are not supported");
        } else if (*content == '%') {
            fail(&parser, parser.lines[i].number, ind + 1, "YAML directives are not supported");
        }
    }

    if (!parser.failed) {
        parser.line_index = 0;
        skip_blank(&parser);
        if (parser.line_index < parser.line_count) {
            int ind = line_indent(&parser, parser.line_index);
            if (!parser.failed) {
                mp_yaml_node *root = parse_block(&parser, ind);
                if (root != NULL && !parser.failed) {
                    skip_blank(&parser);
                    if (parser.line_index < parser.line_count) {
                        fail(&parser, parser.lines[parser.line_index].number, 1,
                             "unexpected trailing content");
                    } else {
                        doc->root = root;
                    }
                }
            }
        } else if (err != NULL) {
            err->line = 1;
            err->col = 1;
            snprintf(err->message, sizeof(err->message), "document is empty");
            parser.failed = true;
        }
    }

    free(copy);
    free(parser.lines);

    if (parser.failed || doc->root == NULL) {
        mp_yaml_free(doc);
        return ESP_ERR_INVALID_ARG;
    }
    *out = doc;
    return ESP_OK;
}

void mp_yaml_free(mp_yaml_doc *doc)
{
    if (doc == NULL) {
        return;
    }
    yaml_chunk_t *chunk = doc->chunks;
    while (chunk != NULL) {
        yaml_chunk_t *next = chunk->next;
        free(chunk);
        chunk = next;
    }
    free(doc);
}

const mp_yaml_node *mp_yaml_root(const mp_yaml_doc *doc)
{
    return doc == NULL ? NULL : doc->root;
}

const mp_yaml_node *mp_yaml_map_get(const mp_yaml_node *map, const char *key)
{
    if (map == NULL || map->type != MP_YAML_MAP || key == NULL) {
        return NULL;
    }
    for (size_t i = 0; i < map->count; i++) {
        if (strcmp(map->pairs[i].key, key) == 0) {
            return map->pairs[i].value;
        }
    }
    return NULL;
}

const char *mp_yaml_type_name(mp_yaml_type_t type)
{
    switch (type) {
    case MP_YAML_NULL: return "null";
    case MP_YAML_SCALAR: return "scalar";
    case MP_YAML_MAP: return "mapping";
    case MP_YAML_SEQ: return "sequence";
    }
    return "unknown";
}
