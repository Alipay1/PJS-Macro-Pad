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
static unsigned count(const uint8_t *f) { return f[6] | (unsigned)f[7] << 8; }

static void check_deck_fonts(mp_blob_t archive)
{
    /* Use the reported labels and uncommon characters not in the static UI.
     * The same deck needs 24/18/16 px keys and 14 px drawer titles. */
    const char *yaml = "version: 1\nstart_page: tools\npages:\n"
        "  - id: tools\n    title: 龘龍\n    grid: {rows: 2, cols: 5}\n    keys:\n"
        "      - {at: [0, 1], label: Mu按键发言, action: {tap: [F14]}}\n"
        "      - {at: [1, 1], label: Mu语音激活, action: {tap: [F19]}}\n"
        "  - id: small\n    grid: {rows: 2, cols: 6}\n    keys:\n"
        "      - {at: [0, 0], label: 激活激活, action: {goto: tools}}\n"
        "  - id: dense\n    grid: {rows: 2, cols: 8}\n    keys:\n"
        "      - {at: [0, 0], label: 言语, action: {goto: tools}}\n";
    mp_config *cfg = NULL;
    assert(mp_config_parse(yaml, strlen(yaml), &cfg, NULL) == ESP_OK);
    const char *wanted[] = {NULL, "龘龍", "言语", "激活", NULL, "言语激活龘龍"};
    for (unsigned slot = 1; slot <= 5; slot++) {
        if (!wanted[slot]) continue;
        mp_blob_t base = mp_drawer_font(slot);
        uint8_t *merged;
        size_t len;
        assert(mp_font_expand((mp_blob_t){archive.data, archive.bytes / 4}, base, cfg, 270,
                              &merged, &len) < 0 && !merged && !len);
        int added = mp_font_expand(archive, base, cfg, 270, &merged, &len);
        assert(added > 0 && mp_font_valid((mp_blob_t){merged, len}, slot));
        unsigned n = count(merged), area = merged[8] * merged[9];
        assert(n == count(base.data) + (unsigned)added);
        const uint8_t *pixels = merged + 16 + 8 * n;
        assert(!memcmp(pixels, base.data + 16 + 8 * count(base.data), area * count(base.data)));
        assert(!memcmp(mp_font_glyph(base.data, 'A'), mp_font_glyph(merged, 'A'), 8));
        for (const char *p = wanted[slot]; *p;) {
            const uint8_t *row = mp_font_glyph(merged, mp_font_next(&p));
            assert(row && row[6] > 0);
            unsigned id = row[4] | (unsigned)row[5] << 8;
            assert(id && id < n);
            unsigned ink = 0;
            for (unsigned j = 0; j < area; ++j) ink += pixels[id * area + j];
            assert(ink > 255 * 12);
        }
        uint8_t *again;
        size_t bytes;
        assert(mp_font_expand(archive, (mp_blob_t){merged, len}, cfg, 270, &again, &bytes) == 0);
        assert(!again && !bytes);
        if (slot == 1) mp_drawer_title_font(merged, len);
        else free(merged);
    }
    mp_config_free(cfg);
}

static void render(const char *bundle, const char *yaml, mp_blob_t archive)
{
    size_t bytes, len;
    uint8_t *pkb = read_all(bundle, &bytes), *doc = read_all(yaml, &len);
    assert(!mp_drawer_assets(pkb, 60));
    assert(mp_drawer_assets(pkb, bytes));
    check_deck_fonts(archive);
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
    assert(argc == 5);
    size_t bytes;
    uint8_t *data = read_all(argv[4], &bytes);
    render(argv[1], argv[3], (mp_blob_t){data, bytes});
    render(argv[2], argv[3], (mp_blob_t){data, bytes});
    free(data);
    puts("drawer fonts, icons, bounds and rotations OK");
}
