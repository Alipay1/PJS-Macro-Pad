/* Validate both PKBs, draw every orientation, check actual text/icon output and
 * ensure that sheet packing and the damage bounds match the guest hit targets. */
#include "mp_drawer_paint.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define PIXELS (MP_PANEL_WIDTH * MP_PANEL_HEIGHT)
static int at(int rot, int x, int y)
{
    int u, v;
    mp_layout_to_panel(rot, x, y, &u, &v);
    return u + v * MP_PANEL_WIDTH;
}
static uint8_t *read_all(const char *path, size_t *n)
{
    FILE *f = fopen(path, "rb");
    assert(f);
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    assert(len > 0);
    rewind(f);
    uint8_t *p = malloc((size_t)len);
    assert(p && fread(p, 1, len, f) == (size_t)len);
    fclose(f);
    *n = len;
    return p;
}
static void render(const char *bundle, const char *yaml)
{
    size_t bytes, len;
    uint8_t *pkb = read_all(bundle, &bytes), *doc = read_all(yaml, &len);
    assert(!mp_drawer_assets(pkb, 60));
    assert(mp_drawer_assets(pkb, bytes));
    mp_config *cfg = NULL;
    mp_config_diag_t diag;
    assert(mp_config_parse((char *)doc, len, &cfg, &diag) == ESP_OK);
    uint16_t *base = malloc(PIXELS * 2), *alt = malloc(PIXELS * 2);
    assert(base && alt);
    const mp_navigation_t *n = mp_config_navigation(cfg);
    int rots[] = {0, 90, 180, 270};
    for (int i = 0; i < 4; i++) {
        int rot = rots[i];
        mp_drawer_layout_t g = mp_drawer_geometry(rot, 64, n);
        assert(g.capacity == 8 && g.pages == 1 && g.body == 184);
        memset(base, 0xa5, PIXELS * 2);
        mp_drawer_paint(base, rot, g, cfg, 0, 0, -1);
        if (i == 0)
            memcpy(alt, base, PIXELS * 2);
        unsigned whites = 0, face_ink = 0;
        int sz = 52, bx = 6 + 8 + sz - 24, by = 6 + (g.ch - sz) / 2 + sz - 19;
        for (int y = 0; y < g.h; y++)
            for (int x = 0; x < g.w; x++) {
                uint16_t p = base[at(rot, x, y)];
                if (y >= g.body)
                    assert(p == 0xa5a5);
                if (i == 2)
                    assert(p == alt[at(0, x, y)]);
                if (x > bx + 2 && x < bx + 24 && y > by + 3 && y < by + 17 && p > 0xd800 &&
                    ((p >> 5) & 63) > 42 && (p & 31) > 18)
                    whites++;
                if (x >= 16 && x < 43 && y >= 26 && y < 52 && p != base[at(rot, 9, 23)])
                    face_ink++;
            }
        assert(whites >= 6 && face_ink > 12);
        mp_navigation_t extreme = {.rows = 6, .cols = 8, .count = 49};
        g = mp_drawer_geometry(rot, 64, &extreme);
        assert(g.capacity == 48 && g.pages == 2 && g.ch >= 48 && g.cw >= 48 && g.body + g.head <= g.h);
    }
    mp_drawer_assets_release();
    mp_config_free(cfg);
    free(base);
    free(alt);
    free(pkb);
    free(doc);
}
int main(int argc, char **argv)
{
    assert(argc == 4);
    render(argv[1], argv[3]);
    render(argv[2], argv[3]);
    puts("drawer fonts, icons, bounds and rotations OK");
}
