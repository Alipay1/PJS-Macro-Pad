#include "mp_config.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_err.h"
#include "mp_mem.h"
#include "mp_keynames.h"
#include "mp_keyboard.h"
#include "mp_yaml.h"

struct mp_config {
    uint32_t generation;
    uint16_t rotation;
    uint8_t brightness;
    uint16_t page_count;
    uint16_t start_page;
    uint16_t button_count;
    mp_navigation_t navigation;
    bool navigation_explicit;
    mp_key_t key_pool[MP_MAX_BUTTONS];
    mp_page_t pages[]; /* SD page descriptors + room for inherited pages */
};

/* ------------------------------------------------------------------ */
/* Diagnostics                                                         */
/* ------------------------------------------------------------------ */

static void diag_set(mp_config_diag_t *diag, const mp_yaml_node *node, const char *path,
                     const char *fmt, ...)
{
    if (diag == NULL) {
        return;
    }
    diag->line = node != NULL ? node->line : 0;
    diag->col = node != NULL ? node->col : 0;
    snprintf(diag->path, sizeof(diag->path), "%s", path != NULL ? path : "");
    va_list args;
    va_start(args, fmt);
    vsnprintf(diag->message, sizeof(diag->message), fmt, args);
    va_end(args);
}

static void diag_pair(mp_config_diag_t *diag, const mp_yaml_pair_t *pair, const char *path,
                      const char *fmt, ...)
{
    if (diag == NULL) {
        return;
    }
    diag->line = pair->line;
    diag->col = pair->col;
    snprintf(diag->path, sizeof(diag->path), "%s", path != NULL ? path : "");
    va_list args;
    va_start(args, fmt);
    vsnprintf(diag->message, sizeof(diag->message), fmt, args);
    va_end(args);
}

/* ------------------------------------------------------------------ */
/* Small helpers                                                       */
/* ------------------------------------------------------------------ */

static bool expect_type(const mp_yaml_node *node, mp_yaml_type_t type, mp_config_diag_t *diag,
                        const char *path)
{
    if (node == NULL) {
        return false;
    }
    if (node->type != type) {
        diag_set(diag, node, path, "expected a %s", mp_yaml_type_name(type));
        return false;
    }
    return true;
}

static bool check_unknown_fields(const mp_yaml_node *map, const char *const *allowed,
                                 size_t allowed_count, mp_config_diag_t *diag, const char *path)
{
    for (size_t i = 0; i < map->count; i++) {
        const char *key = map->pairs[i].key;
        bool known = false;
        for (size_t j = 0; j < allowed_count; j++) {
            if (strcmp(key, allowed[j]) == 0) {
                known = true;
                break;
            }
        }
        if (!known) {
            char where[160];
            if (path != NULL && path[0] != 0) {
                snprintf(where, sizeof(where), "%s.%s", path, key);
            } else {
                snprintf(where, sizeof(where), "%s", key);
            }
            diag_pair(diag, &map->pairs[i], where, "unknown field '%s'", key);
            return false;
        }
    }
    return true;
}

static bool scalar_to_int(const mp_yaml_node *node, int *out)
{
    if (node == NULL || node->type != MP_YAML_SCALAR || node->quoted || node->scalar_len == 0 ||
        node->scalar_len > 9) {
        return false;
    }
    const char *cur = node->scalar;
    const char *end = node->scalar + node->scalar_len;
    bool negative = false;
    if (*cur == '+') {
        cur++;
    } else if (*cur == '-') {
        negative = true;
        cur++;
    }
    if (cur == end) {
        return false;
    }
    int value = 0;
    while (cur < end) {
        if (*cur < '0' || *cur > '9') {
            return false;
        }
        value = value * 10 + (*cur - '0');
        cur++;
    }
    *out = negative ? -value : value;
    return true;
}

static bool scalar_to_bool(const mp_yaml_node *node, bool *out)
{
    if (node->type != MP_YAML_SCALAR || node->quoted) return false;
    if (node->scalar_len == 4 && memcmp(node->scalar, "true", 4) == 0) *out = true;
    else if (node->scalar_len == 5 && memcmp(node->scalar, "false", 5) == 0) *out = false;
    else return false;
    return true;
}

static bool utf8_valid(const char *text, size_t len)
{
    size_t i = 0;
    while (i < len) {
        unsigned char c = (unsigned char)text[i];
        size_t extra;
        if (c < 0x80) {
            i++;
            continue;
        } else if ((c & 0xE0) == 0xC0) {
            extra = 1;
        } else if ((c & 0xF0) == 0xE0) {
            extra = 2;
        } else if ((c & 0xF8) == 0xF0) {
            extra = 3;
        } else {
            return false;
        }
        if (i + extra >= len) {
            return false;
        }
        for (size_t k = 1; k <= extra; k++) {
            if (((unsigned char)text[i + k] & 0xC0) != 0x80) {
                return false;
            }
        }
        i += extra + 1;
    }
    return true;
}

static bool label_valid(const mp_yaml_node *node)
{
    if (node == NULL || node->type != MP_YAML_SCALAR) {
        return false;
    }
    if (node->scalar_len > MP_MAX_LABEL_BYTES) {
        return false;
    }
    if (!utf8_valid(node->scalar, node->scalar_len)) {
        return false;
    }
    for (size_t i = 0; i < node->scalar_len; i++) {
        if ((unsigned char)node->scalar[i] < 0x20 && node->scalar[i] != '\t') {
            return false;
        }
    }
    return true;
}

static bool page_id_valid(const char *text)
{
    size_t len = strlen(text);
    if (len == 0 || len > MP_MAX_PAGE_ID_BYTES) {
        return false;
    }
    for (size_t i = 0; i < len; i++) {
        char c = text[i];
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                  c == '_' || c == '-';
        if (!ok) {
            return false;
        }
    }
    return true;
}

static bool parse_color(const mp_yaml_node *node, uint32_t *out)
{
    if (node == NULL || node->type != MP_YAML_SCALAR || node->scalar_len != 7 ||
        node->scalar[0] != '#') {
        return false;
    }
    uint32_t color = 0;
    for (size_t i = 1; i < 7; i++) {
        char c = node->scalar[i];
        int digit = c >= '0' && c <= '9' ? c - '0'
                  : c >= 'a' && c <= 'f' ? c - 'a' + 10
                  : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (digit < 0) {
            return false;
        }
        color = (color << 4) | (uint32_t)digit;
    }
    *out = color;
    return true;
}

static bool icon_path_valid(const char *path)
{
    size_t len = strlen(path);
    if (len < 12 || len > MP_MAX_ICON_PATH_BYTES || strncmp(path, "/sdcard/", 8) != 0) {
        return false;
    }
    const char *extension = strrchr(path, '.');
    if (extension == NULL) {
        return false;
    }
    static const char *const extensions[] = { ".png", ".ico", ".jpg", ".jpeg", ".gif", ".bmp" };
    bool known = false;
    for (size_t i = 0; i < sizeof(extensions) / sizeof(extensions[0]); i++) {
        const char *a = extension, *b = extensions[i];
        while (*a != '\0' && *b != '\0' &&
               (*a == *b || (*a >= 'A' && *a <= 'Z' && *a - 'A' + 'a' == *b))) {
            a++;
            b++;
        }
        if (*a == '\0' && *b == '\0') {
            known = true;
            break;
        }
    }
    if (!known) {
        return false;
    }
    const char *segment = path + 8;
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)path[i];
        if (c < 0x20 || c == '\\') {
            return false;
        }
    }
    for (const char *p = segment; *p != '\0';) {
        const char *end = strchr(p, '/');
        size_t part = end != NULL ? (size_t)(end - p) : strlen(p);
        if (part == 0 || (part == 2 && p[0] == '.' && p[1] == '.')) {
            return false;
        }
        if (end == NULL) {
            break;
        }
        p = end + 1;
    }
    return true;
}

static bool parse_icon(const mp_yaml_node *node, mp_page_t *page, mp_config_diag_t *diag,
                       const char *path)
{
    if (node == NULL) {
        return true;
    }
    if (!expect_type(node, MP_YAML_MAP, diag, path)) {
        return false;
    }
    static const char *const allowed[] = { "mode", "value", "path" };
    if (!check_unknown_fields(node, allowed, sizeof(allowed) / sizeof(allowed[0]), diag, path)) {
        return false;
    }
    const mp_yaml_node *mode = mp_yaml_map_get(node, "mode");
    if (!expect_type(mode, MP_YAML_SCALAR, diag, path)) {
        diag_set(diag, mode != NULL ? mode : node, path, "icon mode must be ascii or image");
        return false;
    }
    if (strcmp(mode->scalar, "ascii") == 0) {
        const mp_yaml_node *value = mp_yaml_map_get(node, "value");
        if (!expect_type(value, MP_YAML_SCALAR, diag, path) || value->scalar_len != 1 ||
            !((value->scalar[0] >= 'A' && value->scalar[0] <= 'Z') ||
              (value->scalar[0] >= 'a' && value->scalar[0] <= 'z')) ||
            mp_yaml_map_get(node, "path") != NULL) {
            diag_set(diag, value != NULL ? value : node, path,
                     "ascii icon needs one ASCII letter in 'value' and no 'path'");
            return false;
        }
        page->icon.mode = MP_ICON_ASCII;
        page->icon.value = value->scalar[0];
        return true;
    }
    if (strcmp(mode->scalar, "image") == 0) {
        const mp_yaml_node *image = mp_yaml_map_get(node, "path");
        if (!expect_type(image, MP_YAML_SCALAR, diag, path) || !icon_path_valid(image->scalar) ||
            mp_yaml_map_get(node, "value") != NULL) {
            diag_set(diag, image != NULL ? image : node, path,
                     "image icon needs a safe /sdcard/ PNG, ICO, JPG, GIF or BMP 'path'");
            return false;
        }
        page->icon.mode = MP_ICON_IMAGE;
        snprintf(page->icon.path, sizeof(page->icon.path), "%s", image->scalar);
        return true;
    }
    diag_set(diag, mode, path, "icon mode must be ascii or image");
    return false;
}

/* ------------------------------------------------------------------ */
/* Actions                                                             */
/* ------------------------------------------------------------------ */

static bool parse_key_set(const mp_yaml_node *action_value, mp_config_diag_t *diag,
                          const char *path, mp_action_kind_t kind, mp_action_t *out)
{
    if (!expect_type(action_value, MP_YAML_SEQ, diag, path)) {
        return false;
    }
    if (action_value->count == 0) {
        diag_set(diag, action_value, path, "needs at least one key");
        return false;
    }
    uint8_t modifiers = 0;
    uint8_t keys[MP_KEYBOARD_KEYS] = {0};
    uint8_t key_count = 0;
    for (size_t i = 0; i < action_value->count; i++) {
        const mp_yaml_node *item = action_value->items[i];
        if (!expect_type(item, MP_YAML_SCALAR, diag, path)) {
            return false;
        }
        uint16_t usage = 0;
        if (!mp_usage_from_key_name(item->scalar, &usage)) {
            diag_set(diag, item, path, "unknown or reserved key name '%s'", item->scalar);
            return false;
        }
        if (mp_usage_is_modifier(usage)) {
            uint8_t bit = mp_usage_modifier_bit(usage);
            if (modifiers & bit) {
                diag_set(diag, item, path, "duplicate modifier '%s'", item->scalar);
                return false;
            }
            modifiers |= bit;
            continue;
        }
        if (key_count >= MP_KEYBOARD_KEYS) {
            diag_set(diag, item, path, "more than %d keys in one action", MP_KEYBOARD_KEYS);
            return false;
        }
        for (uint8_t k = 0; k < key_count; k++) {
            if (keys[k] == usage) {
                diag_set(diag, item, path, "duplicate key '%s'", item->scalar);
                return false;
            }
        }
        keys[key_count++] = (uint8_t)usage;
    }
    out->kind = kind;
    out->modifiers = modifiers;
    out->key_count = key_count;
    memcpy(out->keys, keys, sizeof(keys));
    return true;
}

static bool parse_sequence(const mp_yaml_node *seq, mp_config_diag_t *diag, const char *path,
                           mp_action_t *out)
{
    char where[192];
    snprintf(where, sizeof(where), "%s.sequence", path);
    if (!expect_type(seq, MP_YAML_SEQ, diag, where)) return false;
    if (!seq->count || seq->count > MP_SEQUENCE_MAX_STEPS) {
        diag_set(diag, seq, where, "sequence requires 1..%d steps", MP_SEQUENCE_MAX_STEPS);
        return false;
    }
    uint8_t state[MP_KEYBOARD_REPORT_SIZE] = {0};
    for (size_t i = 0; i < seq->count; ++i) {
        const mp_yaml_node *step = seq->items[i];
        snprintf(where, sizeof(where), "%s.sequence[%u]", path, (unsigned)i);
        if (!expect_type(step, MP_YAML_MAP, diag, where)) return false;
        const mp_yaml_node *down = mp_yaml_map_get(step, "down");
        const mp_yaml_node *up = mp_yaml_map_get(step, "up");
        if (step->count != 1 || (!down && !up)) {
            diag_set(diag, step, where, "step requires exactly one down or up");
            return false;
        }
        const mp_yaml_node *key = down ? down : up;
        if (!expect_type(key, MP_YAML_SCALAR, diag, where)) return false;
        uint16_t usage;
        if (!mp_usage_from_key_name(key->scalar, &usage)) {
            diag_set(diag, key, where, "unknown or reserved key name '%s'", key->scalar);
            return false;
        }
        mp_key_edge_t edge = { .usage = (uint8_t)usage, .down = down != NULL };
        mp_edge_result_t err = mp_keyboard_apply(state, edge);
        if (err != MP_EDGE_OK) {
            if (err == MP_EDGE_FULL) diag_set(diag, key, where, "more than %d keys held", MP_KEYBOARD_KEYS);
            else diag_set(diag, key, where, "key '%s' is %s", key->scalar,
                          err == MP_EDGE_ALREADY_DOWN ? "already down" : "not down");
            return false;
        }
        out->sequence.steps[i] = edge;
    }
    if (state[0] || state[2]) {
        diag_set(diag, seq->items[seq->count - 1], where, "sequence must release every key");
        return false;
    }
    out->kind = MP_ACTION_SEQUENCE;
    out->sequence.count = (uint8_t)seq->count;
    return true;
}

static bool parse_action(const mp_yaml_node *node, mp_config_diag_t *diag, const char *path,
                         mp_action_t *out, char *goto_id)
{
    if (!expect_type(node, MP_YAML_MAP, diag, path)) {
        return false;
    }
    static const char *const allowed[] = { "tap", "hold", "consumer", "goto", "sequence" };
    if (!check_unknown_fields(node, allowed, sizeof(allowed) / sizeof(allowed[0]), diag, path)) {
        return false;
    }
    const mp_yaml_node *tap = mp_yaml_map_get(node, "tap");
    const mp_yaml_node *hold = mp_yaml_map_get(node, "hold");
    const mp_yaml_node *consumer = mp_yaml_map_get(node, "consumer");
    const mp_yaml_node *go = mp_yaml_map_get(node, "goto");
    if (node->count != 1) {
        diag_set(diag, node, path, "exactly one of tap, hold, consumer, goto or sequence is required");
        return false;
    }
    const mp_yaml_node *seq = mp_yaml_map_get(node, "sequence");
    if (seq) return parse_sequence(seq, diag, path, out);
    if (tap != NULL) {
        return parse_key_set(tap, diag, path, MP_ACTION_TAP, out);
    }
    if (hold != NULL) {
        return parse_key_set(hold, diag, path, MP_ACTION_HOLD, out);
    }
    if (consumer != NULL) {
        if (!expect_type(consumer, MP_YAML_SCALAR, diag, path)) {
            return false;
        }
        uint16_t usage = 0;
        if (!mp_usage_from_consumer_name(consumer->scalar, &usage)) {
            diag_set(diag, consumer, path, "unknown consumer key '%s'", consumer->scalar);
            return false;
        }
        out->kind = MP_ACTION_CONSUMER;
        out->consumer = usage;
        return true;
    }
    if (!expect_type(go, MP_YAML_SCALAR, diag, path)) {
        return false;
    }
    if (!page_id_valid(go->scalar)) {
        diag_set(diag, go, path, "invalid page id '%s'", go->scalar);
        return false;
    }
    snprintf(goto_id, MP_MAX_PAGE_ID_BYTES + 1, "%.*s", MP_MAX_PAGE_ID_BYTES, go->scalar);
    out->kind = MP_ACTION_GOTO;
    out->target_page = 0xFFFF;
    return true;
}

/* ------------------------------------------------------------------ */
/* Pages                                                               */
/* ------------------------------------------------------------------ */

static bool parse_at(const mp_yaml_node *node, mp_config_diag_t *diag, const char *path,
                     const mp_page_t *page, uint8_t *row, uint8_t *col)
{
    if (!expect_type(node, MP_YAML_SEQ, diag, path)) {
        return false;
    }
    if (node->count != 2) {
        diag_set(diag, node, path, "'at' needs exactly [row, col]");
        return false;
    }
    int r = 0;
    int c = 0;
    if (!scalar_to_int(node->items[0], &r) || !scalar_to_int(node->items[1], &c)) {
        diag_set(diag, node, path, "'at' needs two non-negative integers");
        return false;
    }
    if (r < 0 || c < 0) {
        diag_set(diag, node, path, "'at' needs two non-negative integers");
        return false;
    }
    if (r >= page->rows || c >= page->cols) {
        diag_set(diag, node, path, "cell [%d, %d] is outside the %dx%d grid", r, c,
                 (int)page->rows, (int)page->cols);
        return false;
    }
    *row = (uint8_t)r;
    *col = (uint8_t)c;
    return true;
}

static bool parse_page(const mp_yaml_node *node, mp_config *config, mp_page_t *page,
                       uint16_t page_index, char (*goto_ids)[MP_MAX_PAGE_ID_BYTES + 1],
                       mp_config_diag_t *diag)
{
    char path[96];
    snprintf(path, sizeof(path), "pages[%u]", (unsigned)page_index);
    if (!expect_type(node, MP_YAML_MAP, diag, path)) {
        return false;
    }
    static const char *const allowed[] = { "id", "title", "color", "icon", "grid", "keys" };
    if (!check_unknown_fields(node, allowed, sizeof(allowed) / sizeof(allowed[0]), diag, path)) {
        return false;
    }

    const mp_yaml_node *id = mp_yaml_map_get(node, "id");
    if (!expect_type(id, MP_YAML_SCALAR, diag, path)) {
        diag_set(diag, id ? id : node, path, "page needs an 'id'");
        return false;
    }
    if (!page_id_valid(id->scalar)) {
        diag_set(diag, id, path, "invalid page id '%s'", id->scalar);
        return false;
    }
    for (uint16_t i = 0; i < page_index; i++) {
        if (strcmp(config->pages[i].id, id->scalar) == 0) {
            diag_set(diag, id, path, "duplicate page id '%s'", id->scalar);
            return false;
        }
    }
    snprintf(page->id, sizeof(page->id), "%.*s", MP_MAX_PAGE_ID_BYTES, id->scalar);

    const mp_yaml_node *title = mp_yaml_map_get(node, "title");
    if (title != NULL && !expect_type(title, MP_YAML_SCALAR, diag, path)) {
        return false;
    }
    if (title != NULL) {
        if (title->scalar_len > MP_MAX_TITLE_BYTES || !utf8_valid(title->scalar, title->scalar_len)) {
            diag_set(diag, title, path, "title is not valid UTF-8 within %d bytes",
                     MP_MAX_TITLE_BYTES);
            return false;
        }
        snprintf(page->title, sizeof(page->title), "%.*s", MP_MAX_TITLE_BYTES, title->scalar);
    } else {
        snprintf(page->title, sizeof(page->title), "%.*s", MP_MAX_TITLE_BYTES, page->id);
    }

    const mp_yaml_node *color = mp_yaml_map_get(node, "color");
    if (color != NULL) {
        if (!parse_color(color, &page->color)) {
            diag_set(diag, color, path, "color must be quoted '#RRGGBB'");
            return false;
        }
        page->has_color = true;
    }
    char icon_path[128];
    snprintf(icon_path, sizeof(icon_path), "%s.icon", path);
    if (!parse_icon(mp_yaml_map_get(node, "icon"), page, diag, icon_path)) {
        return false;
    }

    const mp_yaml_node *grid = mp_yaml_map_get(node, "grid");
    char grid_path[128];
    snprintf(grid_path, sizeof(grid_path), "%s.grid", path);
    if (!expect_type(grid, MP_YAML_MAP, diag, grid_path)) {
        return false;
    }
    static const char *const grid_allowed[] = { "rows", "cols" };
    if (!check_unknown_fields(grid, grid_allowed, sizeof(grid_allowed) / sizeof(grid_allowed[0]),
                              diag, grid_path)) {
        return false;
    }
    int rows = 0;
    int cols = 0;
    if (!scalar_to_int(mp_yaml_map_get(grid, "rows"), &rows) || rows <= 0 || rows > 8) {
        diag_set(diag, grid, grid_path, "'rows' must be 1..8");
        return false;
    }
    if (!scalar_to_int(mp_yaml_map_get(grid, "cols"), &cols) || cols <= 0 || cols > 8) {
        diag_set(diag, grid, grid_path, "'cols' must be 1..8");
        return false;
    }
    if ((int)rows * cols > MP_MAX_KEYS_PER_PAGE) {
        diag_set(diag, grid, grid_path, "page has %d cells, at most %d are supported",
                 (int)rows * cols, MP_MAX_KEYS_PER_PAGE);
        return false;
    }
    page->rows = (uint8_t)rows;
    page->cols = (uint8_t)cols;
    if (!mp_layout_grid(config->rotation, page->rows, page->cols, NULL)) {
        diag_set(diag, grid, grid_path,
                 "a %dx%d grid leaves cells smaller than %d px at %d degrees", rows, cols,
                 MP_MIN_CELL_PX, (int)config->rotation);
        return false;
    }

    const mp_yaml_node *keys = mp_yaml_map_get(node, "keys");
    if (!expect_type(keys, MP_YAML_SEQ, diag, path)) {
        diag_set(diag, keys ? keys : node, path, "page needs a 'keys' sequence");
        return false;
    }
    if (keys->count > MP_MAX_KEYS_PER_PAGE) {
        diag_set(diag, keys, path, "%u keys on one page, at most %d are supported",
                 (unsigned)keys->count, MP_MAX_KEYS_PER_PAGE);
        return false;
    }
    page->keys = &config->key_pool[config->button_count];
    page->key_count = 0;
    bool explicit_highlights = false;
    mp_key_t *top_left = NULL;
    for (size_t i = 0; i < keys->count; i++) {
        const mp_yaml_node *key = keys->items[i];
        char key_path[128];
        snprintf(key_path, sizeof(key_path), "%.96s.keys[%u]", path, (unsigned)i);
        if (!expect_type(key, MP_YAML_MAP, diag, key_path)) {
            return false;
        }
        static const char *const key_allowed[] = { "at", "label", "highlight", "action" };
        if (!check_unknown_fields(key, key_allowed, sizeof(key_allowed) / sizeof(key_allowed[0]),
                                  diag, key_path)) {
            return false;
        }
        if (config->button_count >= MP_MAX_BUTTONS) {
            diag_set(diag, key, key_path, "more than %d buttons", MP_MAX_BUTTONS);
            return false;
        }
        mp_key_t *dst = &page->keys[page->key_count];
        memset(dst, 0, sizeof(*dst));
        if (!parse_at(mp_yaml_map_get(key, "at"), diag, key_path, page, &dst->row, &dst->col)) {
            return false;
        }
        for (uint16_t k = 0; k < page->key_count; k++) {
            if (page->keys[k].row == dst->row && page->keys[k].col == dst->col) {
                diag_set(diag, key, key_path, "cell [%d, %d] is already used", (int)dst->row,
                     (int)dst->col);
                return false;
            }
        }
        if (dst->row == 0 && dst->col == 0) top_left = dst;
        const mp_yaml_node *highlight = mp_yaml_map_get(key, "highlight");
        if (highlight != NULL) {
            if (!scalar_to_bool(highlight, &dst->highlight)) {
                char where[160];
                snprintf(where, sizeof(where), "%s.highlight", key_path);
                diag_set(diag, highlight, where, "highlight must be true or false");
                return false;
            }
            explicit_highlights = dst->has_highlight = true;
        }
        const mp_yaml_node *label = mp_yaml_map_get(key, "label");
        if (label != NULL) {
            if (!label_valid(label)) {
                diag_set(diag, label, key_path, "label must be UTF-8 within %d bytes",
                         MP_MAX_LABEL_BYTES);
                return false;
            }
            memcpy(dst->label, label->scalar, label->scalar_len + 1);
        }
        char action_path[160];
        snprintf(action_path, sizeof(action_path), "%s.action", key_path);
        const mp_yaml_node *action = mp_yaml_map_get(key, "action");
        if (!expect_type(action, MP_YAML_MAP, diag, action_path)) {
            return false;
        }
        if (!parse_action(action, diag, action_path, &dst->action,
                          goto_ids[config->button_count])) {
            return false;
        }
        page->key_count++;
        config->button_count++;
    }
    if (!explicit_highlights && top_left != NULL) top_left->highlight = true;
    return true;
}

/* ------------------------------------------------------------------ */
/* YAML output                                                         */
/* ------------------------------------------------------------------ */

typedef struct {
    char *data;
    size_t length;
    bool failed;
} yaml_writer_t;

static bool write_raw(yaml_writer_t *writer, const char *text, size_t length)
{
    if (writer->failed || length > MP_CONFIG_MAX_BYTES - writer->length) {
        writer->failed = true;
        return false;
    }
    memcpy(writer->data + writer->length, text, length);
    writer->length += length;
    writer->data[writer->length] = '\0';
    return true;
}

static bool writef(yaml_writer_t *writer, const char *fmt, ...)
{
    if (writer->failed) {
        return false;
    }
    va_list args;
    va_start(args, fmt);
    int written = vsnprintf(writer->data + writer->length, MP_CONFIG_MAX_BYTES + 1 - writer->length,
                            fmt, args);
    va_end(args);
    if (written < 0 || (size_t)written > MP_CONFIG_MAX_BYTES - writer->length) {
        writer->failed = true;
        return false;
    }
    writer->length += (size_t)written;
    return true;
}

static bool write_string(yaml_writer_t *writer, const char *text)
{
    if (!write_raw(writer, "\"", 1)) {
        return false;
    }
    for (const unsigned char *p = (const unsigned char *)text; *p != 0; p++) {
        const char *escape = NULL;
        switch (*p) {
        case '"': escape = "\\\""; break;
        case '\\': escape = "\\\\"; break;
        case '\b': escape = "\\b"; break;
        case '\f': escape = "\\f"; break;
        case '\n': escape = "\\n"; break;
        case '\r': escape = "\\r"; break;
        case '\t': escape = "\\t"; break;
        default: break;
        }
        if (escape != NULL) {
            write_raw(writer, escape, 2);
        } else if (*p < 0x20 || *p == 0x7f) {
            writef(writer, "\\x%02X", *p);
        } else if (!write_raw(writer, (const char *)p, 1)) {
            return false;
        }
    }
    return write_raw(writer, "\"", 1);
}

static bool write_usage(yaml_writer_t *writer, uint8_t usage)
{
    const char *name = mp_usage_key_name(usage);
    return name ? write_raw(writer, name, strlen(name)) : writef(writer, "\"kbd:0x%02X\"", usage);
}

static bool write_action(yaml_writer_t *writer, const mp_config *config, const mp_action_t *action)
{
    if (action->kind == MP_ACTION_SEQUENCE) {
        if (!writef(writer, "{sequence: [")) return false;
        for (unsigned i = 0; i < action->sequence.count; ++i) {
            mp_key_edge_t edge = action->sequence.steps[i];
            if (!writef(writer, "%s{%s: ", i ? ", " : "", edge.down ? "down" : "up") ||
                !write_usage(writer, edge.usage) || !write_raw(writer, "}", 1)) return false;
        }
        return write_raw(writer, "]}", 2);
    }
    if (action->kind == MP_ACTION_CONSUMER) {
        const char *name = mp_usage_consumer_name(action->consumer);
        return name != NULL && writef(writer, "{consumer: %s}", name);
    }
    if (action->kind == MP_ACTION_GOTO) {
        const mp_page_t *target = mp_config_page(config, action->target_page);
        if (target == NULL || !write_raw(writer, "{goto: ", 7) ||
            !write_string(writer, target->id)) {
            return false;
        }
        return write_raw(writer, "}", 1);
    }
    const char *name = action->kind == MP_ACTION_TAP ? "tap" : "hold";
    if (!writef(writer, "{%s: [", name)) {
        return false;
    }
    bool first = true;
    for (unsigned bit = 0; bit < 8; bit++) {
        if ((action->modifiers & (1u << bit)) == 0) {
            continue;
        }
        const char *key = mp_usage_key_name(0xe0 + bit);
        if (key == NULL || !writef(writer, "%s%s", first ? "" : ", ", key)) {
            return false;
        }
        first = false;
    }
    for (uint8_t i = 0; i < action->key_count; i++) {
        if ((!first && !write_raw(writer, ", ", 2)) || !write_usage(writer, action->keys[i])) {
            return false;
        }
        first = false;
    }
    return write_raw(writer, "]}", 2);
}

esp_err_t mp_config_serialize(const mp_config *config, uint8_t brightness,
                              char **text, size_t *length)
{
    if (config == NULL || text == NULL || length == NULL || brightness < 10 || brightness > 100) {
        return ESP_ERR_INVALID_ARG;
    }
    *text = NULL;
    *length = 0;
    yaml_writer_t writer = { .data = mp_malloc(MP_CONFIG_MAX_BYTES + 1) };
    if (writer.data == NULL) {
        return ESP_ERR_NO_MEM;
    }
    writer.data[0] = '\0';
    const mp_page_t *start = mp_config_page(config, config->start_page);
    writef(&writer, "version: 1\nstart_page: %s\ndisplay:\n  rotation: %u\n  brightness: %u\n",
           start != NULL ? start->id : "", (unsigned)config->rotation, (unsigned)brightness);
    if (config->navigation_explicit) {
        const mp_navigation_t *nav = &config->navigation;
        writef(&writer, "navigation:\n  grid: {rows: %u, cols: %u}\n", nav->rows, nav->cols);
        if (nav->targets) {
            writef(&writer, "  pages:\n");
            for (uint16_t i = 0; i < nav->count; ++i)
                writef(&writer, "    - %s\n", config->pages[nav->targets[i]].id);
        }
    }
    writef(&writer, "pages:\n");
    for (uint16_t i = 0; i < config->page_count && !writer.failed; i++) {
        const mp_page_t *page = &config->pages[i];
        writef(&writer, "  - id: %s\n    title: ", page->id);
        write_string(&writer, page->title);
        write_raw(&writer, "\n", 1);
        if (page->has_color) {
            writef(&writer, "    color: \"#%06X\"\n", (unsigned)page->color);
        }
        if (page->icon.mode == MP_ICON_ASCII) {
            writef(&writer, "    icon: {mode: ascii, value: \"%c\"}\n", page->icon.value);
        } else if (page->icon.mode == MP_ICON_IMAGE) {
            write_raw(&writer, "    icon: {mode: image, path: ", 30);
            write_string(&writer, page->icon.path);
            write_raw(&writer, "}\n", 2);
        }
        writef(&writer, "    grid: {rows: %u, cols: %u}\n", page->rows, page->cols);
        if (page->key_count == 0) {
            write_raw(&writer, "    keys: []\n", 13);
            continue;
        }
        write_raw(&writer, "    keys:\n", 10);
        for (uint16_t k = 0; k < page->key_count; k++) {
            const mp_key_t *key = &page->keys[k];
            writef(&writer, "      - {at: [%u, %u], label: ", key->row, key->col);
            write_string(&writer, key->label);
            if (key->has_highlight) writef(&writer, ", highlight: %s", key->highlight ? "true" : "false");
            write_raw(&writer, ", action: ", 10);
            write_action(&writer, config, &key->action);
            write_raw(&writer, "}\n", 2);
        }
    }
    if (writer.failed) {
        free(writer.data);
        return ESP_ERR_INVALID_SIZE;
    }
    *text = writer.data;
    *length = writer.length;
    return ESP_OK;
}

/* ------------------------------------------------------------------ */
/* Document                                                            */
/* ------------------------------------------------------------------ */

/* Keep the firmware wheel order, replacing matching IDs in place. Key data
 * stays in the pool: only page descriptors move. Preserve goto names until
 * the entire page namespace (including firmware targets) is available. */
static bool include_base(mp_config *cfg, const mp_config *base,
                         char (*goto_ids)[MP_MAX_PAGE_ID_BYTES + 1], mp_config_diag_t *diag)
{
    for (uint16_t i = 0; base && i < base->page_count; ++i) {
        const mp_page_t *src = &base->pages[i];
        int at = mp_config_find_page(cfg, src->id);
        if (at < 0) {
            if (src->key_count > MP_MAX_BUTTONS - cfg->button_count) {
                diag_set(diag, NULL, "pages", "combined layout exceeds %d buttons", MP_MAX_BUTTONS);
                return false;
            }
            at = cfg->page_count++;
            mp_page_t *dst = &cfg->pages[at];
            *dst = *src;
            dst->keys = &cfg->key_pool[cfg->button_count];
            memcpy(dst->keys, src->keys, src->key_count * sizeof(*src->keys));
            for (uint16_t k = 0; k < src->key_count; ++k) {
                const mp_action_t *action = &src->keys[k].action;
                if (action->kind == MP_ACTION_GOTO) {
                    strcpy(goto_ids[cfg->button_count + k], base->pages[action->target_page].id);
                }
            }
            cfg->button_count += src->key_count;
        }
        mp_page_t page = cfg->pages[at];
        memmove(&cfg->pages[i + 1], &cfg->pages[i], (at - i) * sizeof(page));
        cfg->pages[i] = page;
    }
    return true;
}

static bool parse_navigation(mp_config *cfg, const mp_yaml_node *node, uint16_t *targets,
                             mp_config_diag_t *diag)
{
    mp_navigation_t *nav = &cfg->navigation;
    *nav = (mp_navigation_t){.rows = 2, .cols = 4, .count = cfg->page_count};
    if (!node) return true;
    cfg->navigation_explicit = true;
    static const char *const allowed[] = {"grid", "pages"}, *const dims[] = {"rows", "cols"};
    if (!expect_type(node, MP_YAML_MAP, diag, "navigation") ||
        !check_unknown_fields(node, allowed, 2, diag, "navigation")) return false;
    const mp_yaml_node *grid = mp_yaml_map_get(node, "grid");
    if (!grid || grid->type != MP_YAML_MAP) {
        diag_set(diag, node, "navigation.grid", "expected grid with rows and cols"); return false;
    }
    if (!check_unknown_fields(grid, dims, 2, diag, "navigation.grid")) return false;
    int rows, cols;
    if (!scalar_to_int(mp_yaml_map_get(grid, "rows"), &rows) || rows < 1 || rows > 6 ||
        !scalar_to_int(mp_yaml_map_get(grid, "cols"), &cols) || cols < 1 || cols > 8) {
        diag_set(diag, grid, "navigation.grid", "rows must be 1..6 and cols 1..8"); return false;
    }
    nav->rows = rows; nav->cols = cols;
    const mp_yaml_node *ids = mp_yaml_map_get(node, "pages");
    if (!ids) return true;
    if (ids->type != MP_YAML_SEQ || !ids->count || ids->count > cfg->page_count) {
        diag_set(diag, ids, "navigation.pages", "expected a nonempty list of distinct page ids"); return false;
    }
    for (size_t i = 0; i < ids->count; ++i) {
        const mp_yaml_node *item = ids->items[i];
        char path[64]; snprintf(path, sizeof(path), "navigation.pages[%u]", (unsigned)i);
        int target = item->type == MP_YAML_SCALAR ? mp_config_find_page(cfg, item->scalar) : -1;
        if (target < 0) { diag_set(diag, item, path, "expected an existing page id"); return false; }
        for (size_t j = 0; j < i; ++j) if (targets[j] == target) {
            diag_set(diag, item, path, "duplicate navigation target '%s'", item->scalar); return false;
        }
        targets[i] = (uint16_t)target;
    }
    nav->targets = targets; nav->count = (uint16_t)ids->count;
    return true;
}

const mp_navigation_t *mp_config_navigation(const mp_config *config)
{
    return config ? &config->navigation : NULL;
}

esp_err_t mp_config_parse(const char *text, size_t len, mp_config **out, mp_config_diag_t *diag)
{
    return mp_config_parse_overlay(NULL, text, len, out, diag);
}

esp_err_t mp_config_parse_overlay(const mp_config *base, const char *text, size_t len,
                                  mp_config **out, mp_config_diag_t *diag)
{
    if (out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    *out = NULL;
    if (diag != NULL) {
        memset(diag, 0, sizeof(*diag));
    }
    if (text == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (len > MP_CONFIG_MAX_BYTES) {
        if (diag != NULL) {
            snprintf(diag->path, sizeof(diag->path), "(file)");
            snprintf(diag->message, sizeof(diag->message),
                     "file is %u bytes, at most %d are allowed", (unsigned)len,
                     MP_CONFIG_MAX_BYTES);
        }
        return ESP_ERR_INVALID_SIZE;
    }

    mp_yaml_doc *doc = NULL;
    mp_yaml_error_t yaml_err;
    esp_err_t err = mp_yaml_parse(text, len, &doc, &yaml_err);
    if (err != ESP_OK) {
        if (diag != NULL) {
            diag->line = yaml_err.line;
            diag->col = yaml_err.col;
            snprintf(diag->path, sizeof(diag->path), "(yaml)");
            snprintf(diag->message, sizeof(diag->message), "%.159s", yaml_err.message);
        }
        return err;
    }

    mp_config *config = NULL;
    char (*goto_ids)[MP_MAX_PAGE_ID_BYTES + 1] = NULL;
    const mp_yaml_node *root = mp_yaml_root(doc);
    bool ok = false;
    do {
        if (!expect_type(root, MP_YAML_MAP, diag, "")) {
            break;
        }
        static const char *const root_allowed[] = { "version", "start_page", "display", "navigation", "pages" };
        if (!check_unknown_fields(root, root_allowed,
                                  sizeof(root_allowed) / sizeof(root_allowed[0]), diag, "")) {
            break;
        }

        int version = 0;
        if (!scalar_to_int(mp_yaml_map_get(root, "version"), &version) || version != 1) {
            diag_set(diag, mp_yaml_map_get(root, "version"), "version", "version must be 1");
            break;
        }

        const mp_yaml_node *pages = mp_yaml_map_get(root, "pages");
        if (!expect_type(pages, MP_YAML_SEQ, diag, "pages")) break;
        if (!pages->count) {
            diag_set(diag, pages, "pages", "pages must not be empty");
            break;
        }
        /* The input byte budget bounds any real file well below UINT16_MAX.
         * Check the index representation before narrowing, including the base. */
        size_t inherited = base ? base->page_count : 0;
        if (pages->count > UINT16_MAX - inherited) {
            diag_set(diag, pages, "pages", "page index overflow");
            break;
        }
        size_t bytes = sizeof(*config) + (pages->count + inherited) * (sizeof(mp_page_t) + sizeof(uint16_t));
        config = mp_calloc(1, bytes);
        goto_ids = mp_calloc(MP_MAX_BUTTONS, sizeof(*goto_ids));
        if (!config || !goto_ids) {
            diag_set(diag, pages, "pages", "not enough memory for page catalogue");
            err = ESP_ERR_NO_MEM;
            break;
        }

        const mp_yaml_node *display = mp_yaml_map_get(root, "display");
        config->rotation = base ? base->rotation : MP_ROTATION_0;
        config->brightness = base ? base->brightness : MP_CONFIG_DEFAULT_BRIGHTNESS;
        if (display != NULL) {
            if (!expect_type(display, MP_YAML_MAP, diag, "display")) {
                break;
            }
            static const char *const display_allowed[] = { "rotation", "brightness" };
            if (!check_unknown_fields(display, display_allowed,
                                      sizeof(display_allowed) / sizeof(display_allowed[0]), diag,
                                      "display")) {
                break;
            }
            const mp_yaml_node *rotation = mp_yaml_map_get(display, "rotation");
            if (rotation != NULL) {
                int value = -1;
                if (!scalar_to_int(rotation, &value) || !mp_rotation_is_valid(value)) {
                    diag_set(diag, rotation, "display.rotation",
                             "rotation must be 0, 90, 180 or 270");
                    break;
                }
                config->rotation = (uint16_t)value;
            }
            const mp_yaml_node *brightness = mp_yaml_map_get(display, "brightness");
            if (brightness != NULL) {
                int value = -1;
                if (!scalar_to_int(brightness, &value) || value < 10 || value > 100) {
                    diag_set(diag, brightness, "display.brightness", "brightness must be 10..100");
                    break;
                }
                config->brightness = (uint8_t)value;
            }
        }

        const mp_yaml_node *start = mp_yaml_map_get(root, "start_page");
        if (!expect_type(start, MP_YAML_SCALAR, diag, "start_page") ||
            !page_id_valid(start->scalar)) {
            diag_set(diag, start, "start_page", "start_page must name a page id");
            break;
        }

        config->page_count = (uint16_t)pages->count;
        bool page_ok = true;
        for (size_t i = 0; i < pages->count; i++) {
            if (!parse_page(pages->items[i], config, &config->pages[i], (uint16_t)i, goto_ids,
                            diag)) {
                page_ok = false;
                break;
            }
        }
        if (!page_ok || !include_base(config, base, goto_ids, diag)) break;

        if (!parse_navigation(config, mp_yaml_map_get(root, "navigation"),
                (uint16_t *)(config->pages + pages->count + inherited), diag)) break;
        int start_index = mp_config_find_page(config, start->scalar);
        if (start_index < 0) {
            diag_set(diag, start, "start_page", "start_page '%s' does not exist", start->scalar);
            break;
        }
        config->start_page = (uint16_t)start_index;

        bool goto_ok = true;
        for (uint16_t p = 0; p < config->page_count && goto_ok; p++) {
            mp_page_t *page = &config->pages[p];
            for (uint16_t k = 0; k < page->key_count; k++) {
                if (page->keys[k].action.kind != MP_ACTION_GOTO) {
                    continue;
                }
                uint16_t ordinal = (uint16_t)(page->keys - config->key_pool) + k;
                int target = mp_config_find_page(config, goto_ids[ordinal]);
                if (target < 0) {
                    diag_set(diag, NULL, "pages", "goto target '%s' does not exist",
                             goto_ids[ordinal]);
                    goto_ok = false;
                    break;
                }
                page->keys[k].action.target_page = (uint16_t)target;
            }
        }
        if (!goto_ok) {
            break;
        }
        ok = true;
    } while (0);

    free(goto_ids);
    mp_yaml_free(doc);
    if (!ok) {
        free(config);
        return err != ESP_OK ? err : ESP_ERR_INVALID_ARG;
    }
    *out = config;
    return ESP_OK;
}

void mp_config_free(mp_config *config)
{
    free(config);
}

uint32_t mp_config_generation(const mp_config *config)
{
    return config->generation;
}

void mp_config_set_generation(mp_config *config, uint32_t generation)
{
    if (config != NULL) {
        config->generation = generation;
    }
}

uint16_t mp_config_rotation(const mp_config *config)
{
    return config->rotation;
}

uint8_t mp_config_brightness(const mp_config *config)
{
    return config != NULL ? config->brightness : MP_CONFIG_DEFAULT_BRIGHTNESS;
}

uint16_t mp_config_page_count(const mp_config *config)
{
    return config->page_count;
}

uint16_t mp_config_start_page(const mp_config *config)
{
    return config->start_page;
}

uint16_t mp_config_button_count(const mp_config *config)
{
    return config->button_count;
}

const mp_page_t *mp_config_page(const mp_config *config, uint16_t index)
{
    if (config == NULL || index >= config->page_count) {
        return NULL;
    }
    return &config->pages[index];
}

int mp_config_find_page(const mp_config *config, const char *id)
{
    if (config == NULL || id == NULL) {
        return -1;
    }
    for (uint16_t i = 0; i < config->page_count; i++) {
        if (strcmp(config->pages[i].id, id) == 0) {
            return (int)i;
        }
    }
    return -1;
}

const mp_key_t *mp_page_key_at(const mp_page_t *page, uint8_t row, uint8_t col)
{
    if (page == NULL) {
        return NULL;
    }
    for (uint16_t i = 0; i < page->key_count; i++) {
        if (page->keys[i].row == row && page->keys[i].col == col) {
            return &page->keys[i];
        }
    }
    return NULL;
}

void mp_action_keyboard_report(const mp_action_t *action, uint8_t report[MP_KEYBOARD_REPORT_SIZE])
{
    memset(report, 0, MP_KEYBOARD_REPORT_SIZE);
    if (!action || (action->kind != MP_ACTION_TAP && action->kind != MP_ACTION_HOLD) ||
        action->key_count > MP_KEYBOARD_KEYS) {
        return;
    }
    report[0] = action->modifiers;
    memcpy(&report[2], action->keys, action->key_count);
}

void mp_action_consumer_report(const mp_action_t *action, uint8_t report[MP_CONSUMER_REPORT_SIZE])
{
    memset(report, 0, MP_CONSUMER_REPORT_SIZE);
    if (!action || action->kind != MP_ACTION_CONSUMER) {
        return;
    }
    report[0] = (uint8_t)(action->consumer & 0xFF);
    report[1] = (uint8_t)(action->consumer >> 8);
}

const char *mp_action_kind_name(mp_action_kind_t kind)
{
    switch (kind) {
    case MP_ACTION_TAP:
        return "tap";
    case MP_ACTION_HOLD:
        return "hold";
    case MP_ACTION_CONSUMER:
        return "consumer";
    case MP_ACTION_GOTO:
        return "goto";
    case MP_ACTION_SEQUENCE:
        return "sequence";
    }
    return "unknown";
}
