/* Drawer chrome uses the very same validated PKB font atlases and image bytes
 * as the guest. Resource views are borrowed only for this guest's lifetime. */
#pragma once
#include "mp_config.h"
#include <stddef.h>
#include <stdint.h>
#include "mp_font.h"
typedef struct {
    const uint8_t *pixels;
    unsigned w, h, psm;
} mp_drawer_icon_t;
typedef struct {
    int w, h, head, rows, cols, cw, ch, body, footer, pages, capacity;
} mp_drawer_layout_t;
mp_drawer_layout_t mp_drawer_geometry(int rotation, int head, const mp_navigation_t *nav);
bool mp_drawer_assets(const uint8_t *pkb, size_t len);
void mp_drawer_assets_release(void);
mp_blob_t mp_drawer_font(unsigned slot);
/* Take ownership of the extended 14 px atlas for the current guest. */
void mp_drawer_title_font(uint8_t *data, size_t bytes);
void mp_drawer_remember_icon(const char *path, const uint8_t *rgba, unsigned w, unsigned h);
/* Cache layer in native panel orientation, filling the rectangle that starts at logical y=0. */
void mp_drawer_paint(uint16_t *pixels, int rotation, mp_drawer_layout_t g, const mp_config *cfg,
                     int sheet, int active, int pressed);
uint16_t mp_drawer_accent(const mp_config *cfg, int active);
