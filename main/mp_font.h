/* DCFA v3 density-1 font atlases shared by PocketJS and the native drawer. */
#pragma once
#include "mp_config.h"

typedef struct {
    const uint8_t *data;
    size_t bytes;
} mp_blob_t;

bool mp_font_valid(mp_blob_t atlas, unsigned slot);
uint32_t mp_font_next(const char **cursor);
const uint8_t *mp_font_glyph(const uint8_t *atlas, uint32_t cp);

/* Returns the number of additional glyphs, zero for a complete baked atlas,
 * or -1 on failure. The caller owns *out when the count is positive. */
int mp_font_expand(mp_blob_t archive, mp_blob_t atlas, const mp_config *config, int rotation,
                   uint8_t **out, size_t *bytes);
