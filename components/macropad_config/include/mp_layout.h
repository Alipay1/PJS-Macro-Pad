/* Page layout and the panel/logical coordinate mapping.
 *
 * The BSP calibrates the panel in portrait orientation (480x854). A page is
 * laid out in logical pixels for the selected rotation; the mapping below
 * turns logical pixels into panel pixels and back. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MP_PANEL_WIDTH 480
#define MP_PANEL_HEIGHT 854

#define MP_MARGIN_PX 10
#define MP_GAP_PX 10
#define MP_NAV_HEIGHT_PX 88
/* Smallest touch target the layout accepts. */
#define MP_MIN_CELL_PX 48

typedef struct {
    int x;
    int y;
    int w;
    int h;
} mp_rect_t;

typedef enum {
    MP_ROTATION_0 = 0,
    MP_ROTATION_90 = 90,
    MP_ROTATION_180 = 180,
    MP_ROTATION_270 = 270,
} mp_rotation_t;

bool mp_rotation_is_valid(int rotation);

/* Logical viewport for a rotation. */
void mp_layout_viewport(int rotation, int *width, int *height);

/* Grid area of a page, excluding the navigation bar at the bottom. Returns
 * false when the cells would be smaller than MP_MIN_CELL_PX. */
bool mp_layout_grid(int rotation, uint8_t rows, uint8_t cols, mp_rect_t *out);

/* One grid cell in logical pixels. */
bool mp_layout_cell(int rotation, uint8_t rows, uint8_t cols, uint8_t row, uint8_t col,
                    mp_rect_t *out);

/* Bottom bar, from left to right. Geometry is shared by painting, touch and trace replay. */
typedef struct {
    mp_rect_t counter, back, wheel, forward, gear;
    int wheel_slots, wheel_pitch;
} mp_nav_layout_t;
void mp_layout_nav(int rotation, mp_nav_layout_t *out);
void mp_layout_wheel(int rotation, mp_rect_t *out);
void mp_layout_gear(int rotation, mp_rect_t *out);

/* Settings screen controls, laid out on the logical viewport. */
typedef enum {
    MP_SETTINGS_NONE = 0,
    MP_SETTINGS_SLIDER = 1,
    MP_SETTINGS_MSC = 3,
    MP_SETTINGS_SAVE,
    MP_SETTINGS_LOAD,
    MP_SETTINGS_CLOSE,
    MP_SETTINGS_BLE,
    MP_SETTINGS_WIFI,
} mp_settings_control_t;

/* Hit test for the settings screen: -1 when nothing is hit, otherwise one of
 * mp_settings_control_t. */
bool mp_layout_settings_rect(int rotation, int control, mp_rect_t *out);
int mp_layout_settings_hit(int rotation, int x, int y);

/* Slider track of the brightness row, in logical pixels. */
void mp_layout_settings_slider(int rotation, mp_rect_t *track);

/* Brightness percent (10..100) for a logical x inside the track. */
int mp_layout_settings_percent(int rotation, int x);

/* Logical -> panel and panel -> logical, matching the PocketJS DPI present
 * path: 90 turns a landscape picture counter-clockwise onto the portrait
 * panel, 270 is the other landscape direction, 180 flips both axes. */
void mp_layout_to_panel(int rotation, int x, int y, int *u, int *v);
void mp_layout_to_logical(int rotation, int u, int v, int *x, int *y);

bool mp_rect_contains(const mp_rect_t *rect, int x, int y);

#ifdef __cplusplus
}
#endif
