#include "mp_layout.h"

#include <stddef.h>

bool mp_rotation_is_valid(int rotation)
{
    return rotation == 0 || rotation == 90 || rotation == 180 || rotation == 270;
}

void mp_layout_viewport(int rotation, int *width, int *height)
{
    int w = MP_PANEL_WIDTH;
    int h = MP_PANEL_HEIGHT;
    if (rotation == 90 || rotation == 270) {
        w = MP_PANEL_HEIGHT;
        h = MP_PANEL_WIDTH;
    }
    if (width != NULL) {
        *width = w;
    }
    if (height != NULL) {
        *height = h;
    }
}

bool mp_layout_grid(int rotation, uint8_t rows, uint8_t cols, mp_rect_t *out)
{
    if (rows == 0 || cols == 0) {
        return false;
    }
    int width = 0;
    int height = 0;
    mp_layout_viewport(rotation, &width, &height);
    int grid_w = width - 2 * MP_MARGIN_PX;
    int grid_h = height - MP_NAV_HEIGHT_PX - 2 * MP_MARGIN_PX;
    /* Keep every grid accepted by the previous layout. Dense pages borrow
     * space from the title band rather than shrinking touch targets. */
    int spare = grid_h - rows * MP_MIN_CELL_PX - (rows - 1) * MP_GAP_PX;
    int header = spare < 0 ? 0 : (spare < 54 ? spare : 54);
    grid_h -= header;
    int cell_w = (grid_w - (int)(cols - 1) * MP_GAP_PX) / cols;
    int cell_h = (grid_h - (int)(rows - 1) * MP_GAP_PX) / rows;
    if (cell_w < MP_MIN_CELL_PX || cell_h < MP_MIN_CELL_PX) {
        return false;
    }
    if (out != NULL) {
        out->x = MP_MARGIN_PX;
        out->y = MP_MARGIN_PX + header;
        out->w = grid_w;
        out->h = grid_h;
    }
    return true;
}

bool mp_layout_cell(int rotation, uint8_t rows, uint8_t cols, uint8_t row, uint8_t col,
                    mp_rect_t *out)
{
    if (out == NULL || row >= rows || col >= cols) {
        return false;
    }
    mp_rect_t grid;
    if (!mp_layout_grid(rotation, rows, cols, &grid)) {
        return false;
    }
    int cell_w = (grid.w - (int)(cols - 1) * MP_GAP_PX) / cols;
    int cell_h = (grid.h - (int)(rows - 1) * MP_GAP_PX) / rows;
    out->x = grid.x + col * (cell_w + MP_GAP_PX);
    out->y = grid.y + row * (cell_h + MP_GAP_PX);
    out->w = cell_w;
    out->h = cell_h;
    return true;
}

void mp_layout_nav(int rotation, mp_nav_layout_t *out)
{
    int width, height;
    mp_layout_viewport(rotation, &width, &height);
    const int y = height - MP_NAV_HEIGHT_PX + MP_MARGIN_PX, h = MP_NAV_HEIGHT_PX - 2 * MP_MARGIN_PX;
    const int arrow_x = MP_MARGIN_PX + h + MP_GAP_PX, arrow_w = MP_MIN_CELL_PX;
    const int inset = arrow_x + arrow_w + MP_GAP_PX;
    out->counter = (mp_rect_t){ MP_MARGIN_PX, y, h, h };
    out->back = (mp_rect_t){ arrow_x, y, arrow_w, h };
    out->wheel = (mp_rect_t){ inset, y, width - 2 * inset, h };
    out->forward = (mp_rect_t){ width - arrow_x - arrow_w, y, arrow_w, h };
    out->gear = (mp_rect_t){ width - MP_MARGIN_PX - h, y, h, h };
    /* Keep room for the 54 px selected icon, including on the narrow portrait bar. */
    out->wheel_slots = out->wheel.w >= 5 * 54 ? 5 : 3;
    int pitch = out->wheel.w / out->wheel_slots;
    out->wheel_pitch = pitch < 74 ? pitch : 74;
}

void mp_layout_wheel(int rotation, mp_rect_t *out)
{
    mp_nav_layout_t nav;
    mp_layout_nav(rotation, &nav);
    *out = nav.wheel;
}

void mp_layout_gear(int rotation, mp_rect_t *out)
{
    if (out == NULL) return;
    mp_nav_layout_t nav;
    mp_layout_nav(rotation, &nav);
    *out = nav.gear;
}

void mp_layout_to_panel(int rotation, int x, int y, int *u, int *v)
{
    switch (rotation) {
    case 90:
        /* Landscape picture turned counter-clockwise onto the panel. */
        *u = y;
        *v = (MP_PANEL_HEIGHT - 1) - x;
        break;
    case 180:
        *u = (MP_PANEL_WIDTH - 1) - x;
        *v = (MP_PANEL_HEIGHT - 1) - y;
        break;
    case 270:
        *u = (MP_PANEL_WIDTH - 1) - y;
        *v = x;
        break;
    case 0:
    default:
        *u = x;
        *v = y;
        break;
    }
}

void mp_layout_to_logical(int rotation, int u, int v, int *x, int *y)
{
    switch (rotation) {
    case 90:
        *x = (MP_PANEL_HEIGHT - 1) - v;
        *y = u;
        break;
    case 180:
        *x = (MP_PANEL_WIDTH - 1) - u;
        *y = (MP_PANEL_HEIGHT - 1) - v;
        break;
    case 270:
        *x = v;
        *y = (MP_PANEL_WIDTH - 1) - u;
        break;
    case 0:
    default:
        *x = u;
        *y = v;
        break;
    }
}

/* Settings screen geometry: margin, a title band, then five rows and the
 * columns inside them, all in logical pixels. */
bool mp_layout_settings_rect(int rotation, int control, mp_rect_t *out)
{
    int w, h;
    mp_layout_viewport(rotation, &w, &h);
    const int m = MP_MARGIN_PX, gap = MP_GAP_PX;
    const int row_h = (h - 2 * m - 50 - 34 - 5 * gap) / 5;
    const int row = control == MP_SETTINGS_SLIDER ? 0 : control == MP_SETTINGS_MSC ? 1 :
                    control == MP_SETTINGS_SAVE || control == MP_SETTINGS_LOAD ? 2 :
                    control == MP_SETTINGS_BLE || control == MP_SETTINGS_WIFI ? 3 : 4;
    if (control < 1 || control == 2 || control > MP_SETTINGS_WIFI || !out) return false;
    *out = (mp_rect_t){m, m + 50 + row * (row_h + gap), w - 2*m, row_h};
    if (row == 2 || row == 3) {
        int half = (out->w - gap) / 2;
        if (control == MP_SETTINGS_LOAD || control == MP_SETTINGS_WIFI) {
            out->x += half + gap;
            out->w -= half + gap;
        } else out->w = half;
    }
    return true;
}

void mp_layout_settings_slider(int rotation, mp_rect_t *track)
{
    mp_rect_t r;
    mp_layout_settings_rect(rotation, MP_SETTINGS_SLIDER, &r);
    *track = (mp_rect_t){ r.x + 20, r.y + r.h * 2 / 3, r.w - 40, 8 };
}

int mp_layout_settings_percent(int rotation, int x)
{
    mp_rect_t track;
    mp_layout_settings_slider(rotation, &track);
    int value = 10;
    if (track.w > 0) {
        int clamped = x;
        if (clamped < track.x) {
            clamped = track.x;
        }
        if (clamped > track.x + track.w) {
            clamped = track.x + track.w;
        }
        value = 10 + (clamped - track.x) * 90 / track.w;
    }
    if (value < 10) {
        value = 10;
    }
    if (value > 100) {
        value = 100;
    }
    return value;
}

int mp_layout_settings_hit(int rotation, int x, int y)
{
    for (int code = MP_SETTINGS_SLIDER; code <= MP_SETTINGS_WIFI; ++code) {
        mp_rect_t rect;
        if (mp_layout_settings_rect(rotation, code, &rect) && mp_rect_contains(&rect, x, y)) return code;
    }
    return -1;
}

bool mp_rect_contains(const mp_rect_t *rect, int x, int y)
{
    if (rect == NULL) {
        return false;
    }
    return x >= rect->x && x < rect->x + rect->w && y >= rect->y && y < rect->y + rect->h;
}
