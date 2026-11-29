#include "mp_boot.h"
#include "mp_layout.h"
#include "assets/boot_art.h"

#include <stddef.h>

#define RGB565(r,g,b) ((uint16_t)(((r) >> 3) << 11 | ((g) >> 2) << 5 | ((b) >> 3)))
static const uint16_t gold = RGB565(255, 210, 63), cyan = RGB565(63, 208, 232),
                      paper = RGB565(243, 242, 235), silver = RGB565(202, 201, 213),
                      rule = RGB565(59, 62, 79), amber = RGB565(247, 191, 140);

typedef struct {
    uint16_t *base;
    int dx, dy;
    const uint8_t *art;
} canvas_t;

static uint16_t mix(uint16_t fg, uint16_t bg, int a)
{
    int r = ((fg >> 11) * a + (bg >> 11) * (15 - a) + 7) / 15;
    int g = (((fg >> 5) & 63) * a + ((bg >> 5) & 63) * (15 - a) + 7) / 15;
    int b = ((fg & 31) * a + (bg & 31) * (15 - a) + 7) / 15;
    return (uint16_t)(r << 11 | g << 5 | b);
}

static void span(canvas_t c, int x, int y, int width, uint16_t color)
{
    int offset = x * c.dx + y * c.dy;
    for (int i = 0; i < width; ++i, offset += c.dx) c.base[offset] = color;
}

static void pill(canvas_t c, int x, int y, int width, int height, uint16_t color)
{
    int radius = height / 2;
    for (int row = 0; row < height; ++row) {
        int v = 2 * row + 1 - height, inset = 0;
        while (inset < radius) {
            int u = height - 2 * inset - 1;
            if (u * u + v * v <= height * height) break;
            ++inset;
        }
        span(c, x + inset, y + row, width - 2 * inset, color);
    }
}

static void draw_mark(canvas_t c, int x, int y)
{
    const uint8_t *run = c.art + boot_mark.offset;
    for (int row = 0; row < boot_mark.height; ++row) {
        for (int col = 0; col < boot_mark.width; ) {
            int count = run[0];
            uint16_t color = run[1] | (uint16_t)run[2] << 8;
            span(c, x + col, y + row, count, color);
            col += count;
            run += 3;
        }
    }
}

static void mask(canvas_t c, int id, int x, int y, uint16_t color)
{
    const uint8_t *run = c.art + boot_masks[id].offset;
    uint16_t shades[16];
    for (int i = 1; i < 16; ++i) shades[i] = mix(color, BOOT_INK, i);
    for (int row = 0; row < boot_masks[id].height; ++row) {
        int col = 0;
        while (col < boot_masks[id].width) {
            int byte = *run++, count = (byte & 15) + 1, alpha = byte >> 4;
            if (alpha) span(c, x + col, y + row, count, shades[alpha]);
            col += count;
        }
    }
}

static void status_line(canvas_t c, int width, int y, const mp_boot_view_t *view)
{
    static const int stages[] = {
        [MP_BOOT_LOCAL_CONFIG] = ART_LOCAL_CONFIG, [MP_BOOT_WIRELESS] = ART_WIRELESS,
        [MP_BOOT_AUDIO] = ART_AUDIO, [MP_BOOT_CARD] = ART_CARD, [MP_BOOT_CONFIG] = ART_CONFIG,
        [MP_BOOT_TOUCH] = ART_TOUCH, [MP_BOOT_USB] = ART_USB,
        [MP_BOOT_KEYBOARD] = ART_KEYBOARD, [MP_BOOT_ERROR] = ART_ERROR,
        [MP_BOOT_RELOADING] = ART_CONFIG, /* 正在加载键表 */
    };
    _Static_assert(MP_BOOT_RETRIES <= 9, "single digit retry counter");
    int parts[6] = { stages[view->stage] }, count = 1;
    if (view->retry) {
        parts[0] = view->stage == MP_BOOT_CARD ? ART_CARD_RETRY : ART_TOUCH_RETRY;
        parts[1] = ART_LEFT; parts[2] = ART_DIGIT_0 + view->retry;
        parts[3] = ART_SLASH; parts[4] = ART_DIGIT_0 + MP_BOOT_RETRIES; parts[5] = ART_RIGHT;
        count = 6;
    }
    int length = 0;
    for (int i = 0; i < count; ++i) length += boot_masks[parts[i]].width;
    int x = (width - length) / 2;
    uint16_t color = view->retry || view->stage == MP_BOOT_ERROR ? amber : paper;
    for (int i = 0; i < count; ++i) {
        mask(c, parts[i], x, y, color);
        x += boot_masks[parts[i]].width;
    }

    if (view->no_touch || view->no_card) {
        const int gap = 18, tw = boot_masks[ART_NO_TOUCH].width, sw = boot_masks[ART_NO_CARD].width;
        x = (width - (view->no_touch ? tw : 0) - (view->no_card ? sw : 0)
             - (view->no_card && view->no_touch ? gap : 0)) / 2;
        y += boot_masks[parts[0]].height + 7;
        if (view->no_touch) { mask(c, ART_NO_TOUCH, x, y, silver); x += tw; }
        if (view->no_card && view->no_touch) { pill(c, x + 7, y + 11, 4, 4, amber); x += gap; }
        if (view->no_card) mask(c, ART_NO_CARD, x, y, silver);
    }
}

void mp_boot_paint(uint16_t *pixels, const uint8_t *art, const mp_boot_view_t *view)
{
    int w, h, u, v, ux, vx, uy, vy;
    mp_layout_viewport(view->rotation, &w, &h);
    mp_layout_to_panel(view->rotation, 0, 0, &u, &v);
    mp_layout_to_panel(view->rotation, 1, 0, &ux, &vx);
    mp_layout_to_panel(view->rotation, 0, 1, &uy, &vy);
    canvas_t c = {pixels + v * MP_PANEL_WIDTH + u,
                  ux - u + (vx - v) * MP_PANEL_WIDTH, uy - u + (vy - v) * MP_PANEL_WIDTH, art};
    for (size_t i = 0; i < (size_t)w * h; ++i) pixels[i] = BOOT_INK;

    bool wide = w > h;
    int title_height = wide ? boot_masks[ART_WIDE_NAME].height : h / 3;
    int title_y = (h - title_height) / 2 - h / 18;
    draw_mark(c, (w - boot_mark.width) / 2, title_y - boot_mark.height - h / 19);
    if (wide) {
        int x = (w - boot_masks[ART_WIDE_PJS].width - boot_masks[ART_WIDE_NAME].width) / 2;
        mask(c, ART_WIDE_PJS, x, title_y, gold);
        mask(c, ART_WIDE_NAME, x + boot_masks[ART_WIDE_PJS].width, title_y, paper);
    } else {
        mask(c, ART_TALL_PJS, (w - boot_masks[ART_TALL_PJS].width) / 2, title_y, gold);
        mask(c, ART_TALL_NAME, (w - boot_masks[ART_TALL_NAME].width) / 2,
             title_y + title_height - boot_masks[ART_TALL_NAME].height, paper);
    }

    int track_y = title_y + title_height + h / 10;
    int progress = view->stage == MP_BOOT_ERROR ? MP_BOOT_KEYBOARD : view->stage;
    const int count = MP_BOOT_KEYBOARD + 1, segment = 14, gap = 6;
    int track_x = (w - (count * (segment + gap) - gap)) / 2;
    for (int i = 0; i < count; ++i) {
        uint16_t color = i <= progress ? cyan : rule;
        if (i == progress && (view->retry || view->stage == MP_BOOT_ERROR)) color = amber;
        if (view->stage == MP_BOOT_RELOADING) {
            unsigned age = (view->phase % count + count - i) % count;
            color = age == 0 ? cyan : age == 1 ? mix(cyan, rule, 9) : age == 2 ? mix(cyan, rule, 4) : rule;
        }
        pill(c, track_x + i * (segment + gap), track_y, segment, 4, color);
    }
    status_line(c, w, track_y + 18, view);
}
