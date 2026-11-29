#include "mp_drawer_paint.h"
#include "mp_mem.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint16_t u16(const uint8_t *p) { return p[0] | (unsigned)p[1] << 8; }
static uint32_t u32(const uint8_t *p) { return u16(p) | (uint32_t)u16(p + 2) << 16; }
static bool within(size_t off, size_t n, size_t len) { return off <= len && n <= len - off; }
static mp_drawer_blob_t pak; /* DCFA v3, density 1 and IMG RGBA8 from this board's own admitted bundle */
static mp_drawer_blob_t fonts[3]; /* regular slots 0:12px, 1:14px, 5:24px */
static const char *const names[] = {"edit", "tools", "media", "web", "slides"};
static mp_drawer_icon_t faces[5][2], arrows[2];
typedef struct {
    char path[MP_MAX_ICON_PATH_BYTES + 1];
    mp_drawer_icon_t image;
} custom_t;
static custom_t *icons;
static unsigned icon_count;
static mp_drawer_blob_t entry(const char *key)
{
    if (!pak.data || pak.bytes < 32)
        return (mp_drawer_blob_t){0};
    const uint8_t *p = pak.data;
    unsigned n = u32(p + 8), table = u32(p + 12), keys = u32(p + 16);
    size_t wanted = strlen(key);
    if (table > pak.bytes || n > (pak.bytes - table) / 24 || keys > pak.bytes)
        return (mp_drawer_blob_t){0};
    for (unsigned i = 0; i < n; i++) {
        const uint8_t *e = p + table + 24 * i;
        size_t k = u32(e + 12), kl = u32(e + 16), off = u32(e + 4), bytes = u32(e + 8);
        if (kl == wanted && within(k, kl, pak.bytes - keys) && !memcmp(p + keys + k, key, kl) &&
            within(off, bytes, pak.bytes))
            return (mp_drawer_blob_t){p + off, bytes};
    }
    return (mp_drawer_blob_t){0};
}
static mp_drawer_icon_t bundled_icon(const char *key)
{
    mp_drawer_blob_t b = entry(key);
    if (b.bytes < 8)
        return (mp_drawer_icon_t){0};
    unsigned w = u16(b.data), h = u16(b.data + 2), psm = b.data[4];
    if ((psm != 0 && psm != 2 && psm != 3) || !w || !h || w > 512 || h > 512 ||
        !within(8, w * h * (psm == 3 ? 4u : 2u), b.bytes))
        return (mp_drawer_icon_t){0};
    return (mp_drawer_icon_t){b.data + 8, w, h, psm};
}
void mp_drawer_assets_release(void)
{
    for (unsigned i = 0; i < icon_count; i++)
        free((void *)icons[i].image.pixels);
    free(icons);
    icons = NULL;
    icon_count = 0;
    pak = (mp_drawer_blob_t){0};
    memset(fonts, 0, sizeof(fonts));
    memset(faces, 0, sizeof(faces));
    memset(arrows, 0, sizeof(arrows));
}
bool mp_drawer_assets(const uint8_t *p, size_t n)
{
    mp_drawer_assets_release();
    if (!p || n < 64 || memcmp(p, "PKBD", 4) || u32(p + 4) != 1 || u32(p + 12) > (n - 64) / 16)
        return false;
    for (unsigned i = 0; i < u32(p + 12); i++) {
        const uint8_t *s = p + 64 + 16 * i;
        if (u32(s) != 4)
            continue;
        size_t off = u32(s + 8), sz = u32(s + 12);
        if (!within(off, sz, n) || sz < 32 || memcmp(p + off, "DCPK", 4) || u32(p + off + 4) != 1)
            return false;
        pak = (mp_drawer_blob_t){p + off, sz};
        break;
    }
    const char *const slots[] = {"ui:font.0", "ui:font.1", "ui:font.5"};
    for (unsigned i = 0; i < 3; i++) {
        mp_drawer_blob_t b = entry(slots[i]);
        if (!b.data || b.bytes < 16 || memcmp(b.data, "DCFA", 4) || u16(b.data + 4) != 3 ||
            b.data[14] != 1)
            return false;
        unsigned count = u16(b.data + 6), cw = b.data[8], ch = b.data[9];
        if (!count || !cw || !ch || count > (b.bytes - 16) / (8 + cw * ch))
            return false;
        fonts[i] = b;
    }
    for (unsigned i = 0; i < 5; i++)
        for (unsigned on = 0; on < 2; on++) {
            char k[48];
            snprintf(k, sizeof(k), "ui:img.icons/wheel-%s%s.png", names[i], on ? "-on" : "");
            faces[i][on] = bundled_icon(k);
            if (!faces[i][on].pixels)
                return false;
        }
    arrows[0] = bundled_icon("ui:img.icons/left.png");
    arrows[1] = bundled_icon("ui:img.icons/right.png");
    return true;
}
void mp_drawer_remember_icon(const char *path, const uint8_t *rgba, unsigned w, unsigned h)
{
    if (!path || !rgba || !w || !h || w > 64 || h > 64 || strlen(path) > MP_MAX_ICON_PATH_BYTES)
        return;
    for (unsigned i = 0; i < icon_count; i++)
        if (!strcmp(icons[i].path, path))
            return;
    /* No SD I/O in the drawer. Bound extra PSRAM to 2 MiB even for unusual catalogs. */
    if (icon_count >= 128)
        return;
    uint8_t *copy = mp_malloc(w * h * 4);
    if (!copy)
        return;
    custom_t *next = mp_realloc(icons, (icon_count + 1) * sizeof(*icons));
    if (!next) {
        free(copy);
        return;
    }
    icons = next;
    memcpy(copy, rgba, w * h * 4);
    strcpy(icons[icon_count].path, path);
    icons[icon_count++].image = (mp_drawer_icon_t){copy, w, h, 3};
}
static inline int imin(int a, int b) { return a < b ? a : b; }
static inline int imax(int a, int b) { return a > b ? a : b; }
mp_drawer_layout_t mp_drawer_geometry(int rot, int head, const mp_navigation_t *nav)
{
    mp_drawer_layout_t g = {0};
    mp_layout_viewport(rot, &g.w, &g.h);
    g.head = head;
    g.rows = nav->rows;
    g.cols = nav->cols;
    g.capacity = g.rows * g.cols;
    g.pages = (nav->count + g.capacity - 1) / g.capacity;
    g.footer = g.pages > 1 ? 46 : 0;
    g.ch = imin(84, (g.h - head - g.footer - 12 - (g.rows - 1) * 4) / g.rows);
    g.cw = (g.w - 12 - (g.cols - 1) * 4) / g.cols;
    g.body = 12 + g.rows * g.ch + (g.rows - 1) * 4 + g.footer;
    return g;
}
#define RGB565(v) ((uint16_t)((((v) >> 19) & 31) << 11 | (((v) >> 10) & 63) << 5 | (((v) >> 3) & 31)))
static const uint16_t ink = RGB565(0x101918), card = RGB565(0x202c2a), well = RGB565(0x182320),
                      line = RGB565(0x374640), text = RGB565(0xf0f3e6), muted = RGB565(0xb4c1b7);
static const uint32_t accents[] = {0xc5e9a8, 0xf2c595, 0xa9dbe4, 0xc7bbef, 0xf0b5b0},
                      tints[] = {0x344d38, 0x514034, 0x2d4950, 0x443e55, 0x543b3b};
static int family(const mp_page_t *p)
{
    for (int i = 0; i < 5; i++)
        if (!strcmp(names[i], p->id))
            return i;
    return -1;
}
static uint16_t theme(const mp_page_t *p, int i, bool tint)
{
    int f = family(p);
    if (f < 0)
        f = i % 5;
    uint32_t rgb = p->has_color ? p->color : accents[f];
    if (tint) {
        if (!p->has_color)
            rgb = tints[f];
        else {
            unsigned r = (((rgb >> 16) & 255) * 24 + 16 * 76 + 50) / 100,
                     g = (((rgb >> 8) & 255) * 24 + 25 * 76 + 50) / 100,
                     b = ((rgb & 255) * 24 + 24 * 76 + 50) / 100;
            rgb = r << 16 | g << 8 | b;
        }
    }
    return RGB565(rgb);
}
uint16_t mp_drawer_accent(const mp_config *c, int i)
{
    const mp_page_t *p = mp_config_page(c, i);
    return p ? theme(p, i, false) : muted;
}
typedef struct {
    uint16_t *base;
    int dx, dy;
} canvas_t;
static canvas_t canvas(uint16_t *p, int rot)
{
    int u, v, a, b, c, d;
    mp_layout_to_panel(rot, 0, 0, &u, &v);
    mp_layout_to_panel(rot, 1, 0, &a, &b);
    mp_layout_to_panel(rot, 0, 1, &c, &d);
    return (canvas_t){p + v * MP_PANEL_WIDTH + u, (b - v) * MP_PANEL_WIDTH + a - u,
                      (d - v) * MP_PANEL_WIDTH + c - u};
}
static inline uint16_t blend(uint16_t a, uint16_t b, unsigned t)
{
    if (t == 255)
        return a;
    if (!t)
        return b;
    unsigned it = 255 - t;
    unsigned red = ((a >> 11) * t + (b >> 11) * it + 127) / 255;
    unsigned green = (((a >> 5) & 63) * t + ((b >> 5) & 63) * it + 127) / 255;
    unsigned blue = ((a & 31) * t + (b & 31) * it + 127) / 255;
    return (uint16_t)(red << 11 | green << 5 | blue);
}
static void fill(canvas_t c, int x, int y, int w, int h, uint16_t color)
{
    for (int j = 0; j < h; j++) {
        uint16_t *at = c.base + (y + j) * c.dy + x * c.dx;
        for (int i = 0; i < w; i++)
            at[i * c.dx] = color;
    }
}
static void rounded(canvas_t c, int x, int y, int w, int h, int rad, uint16_t color)
{
    for (int j = 0; j < h; j++) {
        int edge = imin(j, h - 1 - j), inset = 0;
        if (edge < rad) {
            int v = 2 * (rad - edge) - 1;
            while (inset < rad) {
                int u = 2 * (rad - inset) - 1;
                if (u * u + v * v <= 4 * rad * rad)
                    break;
                inset++;
            }
        }
        fill(c, x + inset, y + j, w - 2 * inset, 1, color);
    }
}
static void image(canvas_t c, mp_drawer_icon_t a, int x, int y, int size, int alpha)
{
    if (!a.pixels)
        return;
    unsigned bpp = a.psm == 3 ? 4 : 2;
    for (int j = 0; j < size; j++) {
        const uint8_t *row = a.pixels + (unsigned)j * a.h / size * a.w * bpp;
        uint16_t *at = c.base + (y + j) * c.dy + x * c.dx;
        for (int i = 0; i < size; i++) {
            const uint8_t *p = row + (unsigned)i * a.w / size * bpp;
            uint16_t col;
            unsigned opacity = 255;
            if (a.psm == 0) { /* PKB RGB565 stores red in the LOW five bits; the panel uses R5:G6:B5. */
                unsigned v = u16(p);
                col = (uint16_t)(((v & 31) << 11) | (v & 0x7e0) | (v >> 11));
            } else if (a.psm == 2) {
                unsigned v = u16(p);
                col =
                    RGB565(((v & 15) * 17 << 16) | (((v >> 4) & 15) * 17 << 8) | (((v >> 8) & 15) * 17));
                opacity = (v >> 12) * 17;
            } else {
                col = RGB565(((unsigned)p[0] << 16) | (p[1] << 8) | p[2]);
                opacity = p[3];
            }
            unsigned t = (opacity * alpha + 127) / 255;
            if (t)
                at[i * c.dx] = blend(col, at[i * c.dx], t);
        }
    }
}
static unsigned scalar(const char **cursor)
{
    const unsigned char *p = (const unsigned char *)*cursor;
    unsigned n = *p++, a = 0;
    if (n >= 0xf0) {
        a = 3;
        n &= 7;
    } else if (n >= 0xe0) {
        a = 2;
        n &= 15;
    } else if (n >= 0xc0) {
        a = 1;
        n &= 31;
    }
    while (a-- && (*p & 0xc0) == 0x80)
        n = n << 6 | (*p++ & 63);
    *cursor = (const char *)p;
    return n;
}
static const uint8_t *glyph(const uint8_t *f, unsigned ch)
{
    unsigned lo = 0, hi = u16(f + 6);
    while (lo < hi) {
        unsigned m = (lo + hi) / 2;
        const uint8_t *r = f + 16 + 8 * m;
        unsigned cp = u32(r);
        if (cp == ch)
            return r;
        if (cp < ch)
            lo = m + 1;
        else
            hi = m;
    }
    return NULL;
}
static void caption(canvas_t c, int index, int x, int y, int w, int h, const char *s, uint16_t color,
                    bool center)
{
    const uint8_t *f = fonts[index].data;
    if (!f || w <= 0 || h <= 0)
        return;
    int cw = f[8], ch = f[9], count = u16(f + 6), width = 0, used = 0;
    const uint8_t *runs[MP_MAX_TITLE_BYTES + 3];
    bool ellipsis = false;
    for (const char *v = s; *v && used < MP_MAX_TITLE_BYTES + 1;) {
        const uint8_t *r = glyph(f, scalar(&v));
        int adv = r ? r[6] : cw;
        if (width + adv > w) {
            ellipsis = true;
            break;
        }
        runs[used++] = r;
        width += adv;
    }
    if (ellipsis) {
        const uint8_t *r = glyph(f, 0x2026);
        int adv = r ? r[6] : cw;
        while (used && width + adv > w) {
            const uint8_t *last = runs[--used];
            width -= last ? last[6] : cw;
        }
        if (adv <= w) {
            runs[used++] = r;
            width += adv;
        }
    }
    int pen = x + (center ? (w - width) / 2 : 0), top = y + (h - ch) / 2;
    for (int k = 0; k < used; k++) {
        const uint8_t *r = runs[k];
        unsigned id = r ? u16(r + 4) : 0;
        if (id >= (unsigned)count)
            id = 0;
        int left = pen - (r ? r[7] : 0);
        const uint8_t *a = f + 16 + count * 8 + id * cw * ch;
        for (int j = imax(0, y - top); j < imin(ch, y + h - top); j++) {
            for (int i = imax(0, x - left); i < imin(cw, x + w - left); i++) {
                unsigned t = a[j * cw + i];
                if (t) {
                    uint16_t *p = c.base + (top + j) * c.dy + (left + i) * c.dx;
                    *p = blend(color, *p, t);
                }
            }
        }
        pen += r ? r[6] : cw;
    }
}
void mp_drawer_paint(uint16_t *pixels, int rotation, mp_drawer_layout_t g, const mp_config *cfg,
                     int sheet, int active, int pressed)
{
    canvas_t c = canvas(pixels, rotation);
    fill(c, 0, 0, g.w, g.body, line);
    fill(c, 1, 1, g.w - 2, g.body - 2, well);
    const mp_navigation_t *n = mp_config_navigation(cfg);
    int first = sheet * g.capacity;
    for (int slot = 0; slot < g.capacity && first + slot < n->count; slot++) {
        int ordinal = first + slot, idx = n->targets ? n->targets[ordinal] : ordinal;
        const mp_page_t *p = mp_config_page(cfg, idx);
        int x = 6 + slot % g.cols * (g.cw + 4), y = 6 + slot / g.cols * (g.ch + 4),
            size = imin(52, imin(g.ch - 5, g.cw - 6));
        int ix = x + (g.cw < 100 ? (g.cw - size) / 2 : 8), iy = y + (g.ch - size) / 2;
        uint16_t accent = theme(p, idx, false);
        rounded(c, x, y, g.cw, g.ch, 8, idx == active ? accent : line);
        rounded(c, x + 1, y + 1, g.cw - 2, g.ch - 2, 7,
                idx == active || ordinal == pressed ? theme(p, idx, true) : card);
        mp_drawer_icon_t icon = {0};
        int f = family(p);
        if (p->icon.mode == MP_ICON_DEFAULT && f >= 0)
            icon = faces[f][idx == active];
        else if (p->icon.mode == MP_ICON_IMAGE) {
            for (unsigned i = 0; i < icon_count; i++)
                if (!strcmp(icons[i].path, p->icon.path)) {
                    icon = icons[i].image;
                    break;
                }
        }
        if (icon.pixels)
            image(c, icon, ix, iy, size, 255);
        else {
            char l = p->icon.mode == MP_ICON_ASCII ? p->icon.value : p->id[0];
            char letter[] = {l >= 'a' && l <= 'z' ? l - 32 : l, 0};
            caption(c, 2, ix, iy, size, size, letter, accent, true);
        }
        if (g.cw >= 100)
            caption(c, 1, ix + size + 9, y, g.cw - size - 23, g.ch, p->title, text, false);
        int bx = ix + size - 24, by = iy + size - 19;
        rounded(c, bx, by, 28, 20, 6, accent);
        rounded(c, bx + 1, by + 1, 26, 18, 5, ink);
        char num[8];
        snprintf(num, sizeof(num), "%02u", (unsigned)idx + 1);
        caption(c, 0, bx, by, 28, 20, num, text, true);
    }
    if (g.footer) {
        int y = g.body - g.footer;
        image(c, arrows[0], 24, y + 10, 28, sheet > 0 ? 255 : 76);
        image(c, arrows[1], g.w - 52, y + 10, 28, sheet + 1 < g.pages ? 255 : 76);
        char value[24];
        snprintf(value, sizeof(value), "%d / %d", sheet + 1, g.pages);
        caption(c, 1, 80, y, g.w - 160, g.footer, value, muted, true);
    }
}
