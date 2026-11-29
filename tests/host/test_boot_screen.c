/* Native boot flow and panel rendering, including both reversed orientations. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mp_boot.h"
#include "mp_layout.h"

static unsigned calls, succeed_at;

static void progress(unsigned retry, void *count)
{
    assert(retry == calls && retry == *(unsigned *)count);
    ++*(unsigned *)count;
}

static esp_err_t attempt(void)
{
    return ++calls == succeed_at ? ESP_OK : ESP_ERR_TIMEOUT;
}

static void check_attempts(unsigned success, unsigned expected)
{
    unsigned updates = 0;
    calls = 0; succeed_at = success;
    assert(mp_boot_try(attempt, progress, &updates) == (success ? ESP_OK : ESP_ERR_TIMEOUT));
    assert(updates == expected && calls == expected);
}

static uint16_t panel[MP_PANEL_WIDTH * MP_PANEL_HEIGHT + 2];
static uint16_t *const frame = panel + 1;

static uint16_t pixel(int rot, int x, int y)
{
    int u, v;
    mp_layout_to_panel(rot, x, y, &u, &v);
    return frame[v * MP_PANEL_WIDTH + u];
}

static unsigned hash(int rot, int top, int bottom)
{
    int w; mp_layout_viewport(rot, &w, NULL);
    unsigned n = 2166136261u;
    for (int y = top; y < bottom; ++y) for (int x = 0; x < w; ++x) n = (n ^ pixel(rot, x, y)) * 16777619u;
    return n;
}

int main(int argc, char **argv)
{
    assert(argc == 2 || argc == 3);
    FILE *f = fopen(argv[1], "rb"); assert(f);
    fseek(f, 0, SEEK_END); size_t size = (size_t)ftell(f); rewind(f);
    uint8_t *art = malloc(size); assert(art && fread(art, 1, size, f) == size); fclose(f);
    check_attempts(1, 1); check_attempts(3, 3); check_attempts(6, 6); check_attempts(0, 6);
    panel[0] = 0xf731; panel[sizeof(panel)/sizeof(*panel)-1] = 0xb492;
    unsigned fingerprints[4];
    for (int rot = 0; rot < 360; rot += 90) {
        int w, h; mp_layout_viewport(rot, &w, &h);
        int top = w > h ? h/3 : (h - h/3)/2 - h/18;
        int bottom = w > h ? h*3/5 : top + h/3;
        mp_boot_view_t view = {.rotation = (uint16_t)rot, .stage = MP_BOOT_TOUCH, .retry = 1};
        mp_boot_paint(frame, art, &view);
        fingerprints[rot/90] = hash(rot, 0, h);
        uint16_t bg = pixel(rot, 0, 0);
        size_t gold = 0, pink = 0, cyan = 0;
        for (int y = 0; y < top; ++y) for (int x = 0; x < w; ++x) {
            uint16_t c = pixel(rot, x, y);
            gold += c == 0xfe87; pink += c == 0xfaf3; cyan += c == 0x3e9d;
        }
        assert(gold > 250 && pink > 180 && cyan > 30);
        int x0 = w, x1 = -1, y0 = h, y1 = -1;
        for (int y = top; y < bottom; ++y) for (int x = 0; x < w; ++x) {
            if (pixel(rot, x, y) == bg) continue;
            if (x0 > x) x0 = x;
            if (x1 < x) x1 = x;
            if (y0 > y) y0 = y;
            if (y1 < y) y1 = y;
        }
        int title_h = y1 - y0 + 1, title_w = x1 - x0 + 1;
        if (w > h) assert(title_h < h/4 && title_w > 8*title_h && title_w < 9*title_h);
        else assert(title_h >= h/3 - 2 && title_h <= h/3);
        assert(x0 >= w/15 && w-1-x1 >= w/15 && abs(x0 - (w-1-x1)) <= 2);
        unsigned title = hash(rot, top, bottom), last = hash(rot, bottom, h);
        for (unsigned i = 2; i <= MP_BOOT_RETRIES; ++i) {
            view.retry = i; mp_boot_paint(frame, art, &view);
            unsigned current = hash(rot, bottom, h);
            assert(last != current && hash(rot, top, bottom) == title); last = current;
        }
        view.stage = MP_BOOT_CARD; mp_boot_paint(frame, art, &view);
        assert(hash(rot, bottom, h) != last);
        view.retry = 0;
        unsigned stages[MP_BOOT_ERROR + 1];
        for (int i = MP_BOOT_LOCAL_CONFIG; i <= MP_BOOT_ERROR; ++i) {
            view.stage = (mp_boot_stage_t)i; mp_boot_paint(frame, art, &view);
            stages[i] = hash(rot, bottom, h);
            assert(hash(rot, top, bottom) == title);
            for (int j = 0; j < i; ++j) assert(stages[i] != stages[j]);
        }
        view.stage = MP_BOOT_RELOADING;
        unsigned trail[MP_BOOT_KEYBOARD + 1];
        for (unsigned phase = 0; phase < MP_BOOT_KEYBOARD + 1; ++phase) {
            view.phase = phase;
            mp_boot_paint(frame, art, &view);
            assert(hash(rot, top, bottom) == title);
            trail[phase] = hash(rot, bottom, h);
            for (unsigned j = 0; j < phase; ++j) assert(trail[j] != trail[phase]);
        }
        ++view.phase;
        mp_boot_paint(frame, art, &view);
        assert(hash(rot, bottom, h) == trail[0]);
        view.stage = MP_BOOT_KEYBOARD;
        unsigned notices[4];
        for (int i = 0; i < 4; ++i) {
            view.no_touch = i & 1; view.no_card = i & 2; mp_boot_paint(frame, art, &view);
            notices[i] = hash(rot, bottom, h);
            for (int j = 0; j < i; ++j) assert(notices[i] != notices[j]);
        }
        if (argc == 3 && rot < 180) {
            view.stage = rot ? MP_BOOT_TOUCH : MP_BOOT_CARD; view.retry = 1;
            view.no_touch = view.no_card = false; mp_boot_paint(frame, art, &view);
            char path[1024]; snprintf(path, sizeof(path), "%s-%d.ppm", argv[2], rot);
            f = fopen(path, "wb"); assert(f); fprintf(f, "P6\n%d %d\n255\n", w, h);
            for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
                unsigned rgb = pixel(rot, x, y);
                fputc((rgb >> 11)*255/31, f); fputc(((rgb >> 5)&63)*255/63, f); fputc((rgb&31)*255/31, f);
            }
            fclose(f);
        }
        assert(panel[0] == 0xf731 && panel[sizeof(panel)/sizeof(*panel)-1] == 0xb492);
    }
    assert(fingerprints[0] == fingerprints[2] && fingerprints[1] == fingerprints[3]);
    free(art); puts("boot retries, status counter, title bounds and four rotations OK");
    return 0;
}
