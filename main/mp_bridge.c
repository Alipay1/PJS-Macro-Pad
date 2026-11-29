#include "mp_bridge.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "mp_audio.h"
#include "mp_display.h"
#include "mp_drawer_paint.h"
#include "mp_ble.h"
#include "mp_hid.h"
#include "mp_image.h"
#include "mp_keynames.h"
#include "mp_layout.h"
#include "mp_page_history.h"
#include "mp_system.h"
#include "mp_wifi.h"
#include "quickjs.h"

static const char *TAG = "mp_bridge";

#define MP_BRIDGE_NONE (-1)
#define MP_BRIDGE_WHEEL (-4)
#define MP_BRIDGE_NAV_GEAR (-5)
#define MP_BRIDGE_HISTORY_BACK (-6)
#define MP_BRIDGE_HISTORY_FORWARD (-7)

typedef struct {
    mp_config *config;
    uint32_t generation;
    mp_page_history_t history;
    uint16_t rotation;
    bool usb;
    bool error;
    char error_text[160];
    int32_t pressed;
    int32_t pending;
    int32_t settings_pressed;
    bool settings_dragging;
    bool settings_open;
    bool drawer_open;
    uint8_t settings_view;
    bool hold_active;
    mp_bridge_request_t request;
    char active_key[MP_PROFILE_KEY_MAX + 1], requested_key[MP_PROFILE_KEY_MAX + 1];
    mp_profile_list_t profiles;
    uint32_t files_revision;
    esp_err_t files_error;
    bool files_scanning;
    mp_bridge_stats_t stats;
} bridge_state_t;

static bridge_state_t s_state;
static SemaphoreHandle_t s_lock;

static void lock(void)
{
    if (s_lock != NULL) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
    }
}

static void unlock(void)
{
    if (s_lock != NULL) {
        xSemaphoreGive(s_lock);
    }
}

/* ------------------------------------------------------------------ */
/* Page state                                                          */
/* ------------------------------------------------------------------ */

static uint16_t current_index_locked(void)
{
    return mp_history_current(&s_state.history);
}

static const mp_page_t *current_page_locked(void)
{
    return mp_config_page(s_state.config, current_index_locked());
}

static void page_changed_locked(void)
{
    mp_hid_release_all();
    mp_ble_release_all();
    s_state.pressed = MP_BRIDGE_NONE;
    s_state.pending = MP_BRIDGE_NONE;
    s_state.hold_active = false;
    ESP_LOGI(TAG, "page %u", (unsigned)current_index_locked());
}

static void visit_page_locked(uint16_t target)
{
    if (mp_config_page(s_state.config, target) && mp_history_visit(&s_state.history, target))
        page_changed_locked();
}

static int32_t hit_test_locked(int x, int y)
{
    const mp_page_t *page = current_page_locked();
    if (s_state.drawer_open) return MP_BRIDGE_NONE; /* never leak modal taps to HID */
    const uint16_t rotation = s_state.rotation;
    mp_nav_layout_t nav;
    mp_layout_nav(rotation, &nav);
    if (mp_rect_contains(&nav.wheel, x, y)) return MP_BRIDGE_WHEEL;
    if (mp_rect_contains(&nav.gear, x, y)) return MP_BRIDGE_NAV_GEAR;
    if (mp_rect_contains(&nav.back, x, y))
        return mp_history_can_back(&s_state.history) ? MP_BRIDGE_HISTORY_BACK : MP_BRIDGE_NONE;
    if (mp_rect_contains(&nav.forward, x, y))
        return mp_history_can_forward(&s_state.history) ? MP_BRIDGE_HISTORY_FORWARD : MP_BRIDGE_NONE;
    if (!page) return MP_BRIDGE_NONE;
    for (uint8_t row = 0; row < page->rows; row++) {
        for (uint8_t col = 0; col < page->cols; col++) {
            mp_rect_t cell;
            if (!mp_layout_cell(rotation, page->rows, page->cols, row, col, &cell)) {
                continue;
            }
            if (mp_rect_contains(&cell, x, y) && mp_page_key_at(page, row, col) != NULL) {
                return (row << 8) | col;
            }
        }
    }
    return MP_BRIDGE_NONE;
}

static void cancel_locked(void)
{
    if (s_state.hold_active) {
        mp_hid_hold_release();
        mp_ble_hold_release();
        s_state.hold_active = false;
    }
    s_state.pressed = MP_BRIDGE_NONE;
    s_state.pending = MP_BRIDGE_NONE;
}

bool mp_bridge_trace_ready(void)
{
    lock();
    bool ok = !s_state.settings_open && !s_state.drawer_open && s_state.pressed == MP_BRIDGE_NONE && !s_state.hold_active &&
              s_state.config && mp_config_page_count(s_state.config) > 1;
    unlock();
    return ok;
}

#ifdef MP_BOARD_HIL
bool mp_bridge_ui_tap_allowed(int x, int y, uint64_t *epoch)
{
    lock();
    int w,h; mp_layout_viewport(s_state.rotation,&w,&h);
    const mp_page_t *p = current_page_locked(); mp_rect_t grid;
    bool header = p && mp_layout_grid(s_state.rotation,p->rows,p->cols,&grid) && y < grid.y;
    mp_nav_layout_t nav; mp_layout_nav(s_state.rotation,&nav);
    bool gear = mp_rect_contains(&nav.gear,x,y);
    bool allowed = x >= 0 && x < w && y >= 0 && y < h && !s_state.hold_active &&
                   (s_state.drawer_open || s_state.settings_open || header || gear);
    *epoch = ((uint64_t)s_state.generation << 32) | ((uint32_t)s_state.settings_view << 24) |
             ((unsigned)s_state.settings_open << 23) | ((unsigned)s_state.drawer_open << 22) |
             current_index_locked();
    unlock(); return allowed;
}
/* Read-only receipts let HIL select a file by identity instead of guessing a
 * row (especially important before exercising Save). Print outside the lock. */
void mp_bridge_ui_report(int index)
{
    char key[MP_PROFILE_KEY_MAX + 1];
    lock();
    bool open=s_state.settings_open, drawer=s_state.drawer_open, scanning=s_state.files_scanning;
    unsigned view=s_state.settings_view, count=s_state.profiles.count, page=current_index_locked()+1;
    uint32_t generation=s_state.generation, rev=s_state.files_revision, actions=s_state.stats.actions;
    bool ok=index < 0 || (open && view==3 && !scanning && (unsigned)index<count);
    snprintf(key,sizeof(key),"%s",index<0?s_state.active_key:ok?s_state.profiles.keys[index]:"");
    unlock();
    if (index<0) printf("MPUI STATE %u %u %u %u %u %u %lu %lu %lu %s\n",open,view,drawer,scanning,
        count,page,(unsigned long)generation,(unsigned long)rev,(unsigned long)actions,*key?key:"(builtin)");
    else if (ok) printf("MPUI FILE %d %s\n",index,key);
    else puts("MPUI REJECT");
}
esp_err_t mp_bridge_nav_probe(char op, mp_nav_probe_t *out)
{
    esp_err_t err = ESP_ERR_INVALID_STATE;
    lock();
    const mp_page_t *page = current_page_locked();
    if (page && !s_state.settings_open) {
        *out = (mp_nav_probe_t){.generation=s_state.generation, .actions=s_state.stats.actions,
            .page=current_index_locked(), .rotation=s_state.rotation,
            .back=mp_history_can_back(&s_state.history), .forward=mp_history_can_forward(&s_state.history)};
        strcpy(out->id, page->id);
        err = ESP_OK;
        if (op == 'B' || op == 'F') {
            mp_nav_layout_t nav;
            mp_layout_nav(s_state.rotation, &nav);
            out->target = op == 'B' ? nav.back : nav.forward;
        } else if (op == 'G') {
            err = ESP_ERR_NOT_FOUND;
            for (unsigned i = 0; i < page->key_count; ++i) {
                const mp_key_t *k = &page->keys[i];
                if (k->action.kind == MP_ACTION_GOTO && k->action.target_page != out->page &&
                    mp_layout_cell(out->rotation, page->rows, page->cols, k->row, k->col, &out->target)) {
                    err = ESP_OK;
                    break;
                }
            }
        } else if (op != 'S') err = ESP_ERR_INVALID_ARG;
    }
    unlock();
    return err;
}
#endif

esp_err_t mp_bridge_preview(int page)
{
    lock();
    esp_err_t err = ESP_OK;
    if (s_state.pressed != MP_BRIDGE_NONE || s_state.settings_dragging ||
        (s_state.settings_open && s_state.settings_pressed >= 0) || s_state.hold_active) {
        err = ESP_ERR_INVALID_STATE;
    } else if (page < -1 || (page >= 0 && (!s_state.config || page >= mp_config_page_count(s_state.config)))) {
        err = ESP_ERR_INVALID_ARG;
    } else {
        s_state.settings_pressed = MP_BRIDGE_NONE;
        if(s_state.drawer_open)mp_display_drawer_target(false,s_state.config,current_index_locked(),s_state.rotation);
        s_state.drawer_open = false;
        s_state.settings_open = page == -1;
        s_state.settings_view = 0;
        if (page >= 0 && page != current_index_locked()) {
            mp_history_reset(&s_state.history, (uint16_t)page);
            page_changed_locked();
        }
    }
    unlock();
    return err;
}

static void fire_locked(const mp_key_t *key)
{
    switch (key->action.kind) {
    case MP_ACTION_SEQUENCE:
    case MP_ACTION_TAP:
        mp_hid_tap(&key->action);
        mp_ble_tap(&key->action);
        break;
    case MP_ACTION_CONSUMER:
        mp_hid_consumer(&key->action);
        mp_ble_consumer(&key->action);
        break;
    case MP_ACTION_GOTO:
        visit_page_locked(key->action.target_page);
        break;
    case MP_ACTION_HOLD:
        break;
    }
    s_state.stats.actions++;
}

#ifdef MP_HIL_KEY_CAPTURE
static int32_t touch_down_locked(int x, int y);
static void touch_up_locked(int x, int y);

esp_err_t mp_bridge_route_info(int32_t *route_page, int32_t *previous_page)
{
    lock();
    *route_page = mp_config_find_page(s_state.config, "ad-route");
    *previous_page = s_state.settings_open ? -1 : current_index_locked();
    unlock();
    return *route_page >= 0 ? ESP_OK : ESP_ERR_NOT_FOUND;
}

esp_err_t mp_bridge_test_route(mp_route_test_t test, int32_t *actual_kind)
{
    /* Exercise SD/backup bindings as installed, or parse an explicit sequence
     * without replacing the user's card. Refuse remapped keys and BLE output. */
    static const char fixture[] = "version: 1\nstart_page: ad-route\npages:\n  - id: ad-route\n"
        "    grid: {rows: 2, cols: 5}\n    keys:\n      - {at: [0, 4], action: {sequence: "
        "[{down: LEFT_SHIFT}, {down: SPACE}, {up: SPACE}, {up: LEFT_SHIFT}]}}\n";
    static const mp_key_edge_t shift_space[] = {{0xe1, true}, {0x2c, true}, {0x2c, false}, {0xe1, false}};
    mp_config *tmp = NULL;
    if (test == MP_TEST_SEQUENCE) {
        esp_err_t err = mp_config_parse(fixture, sizeof(fixture) - 1, &tmp, NULL);
        if (err != ESP_OK) return err;
    }
    lock();
    const mp_config *cfg = tmp ? tmp : s_state.config;
    int p = mp_config_find_page(cfg, "ad-route");
    bool plain = test == MP_TEST_DIRECTION;
    const mp_key_t *key = p < 0 ? NULL : mp_page_key_at(mp_config_page(cfg, p), plain ? 1 : 0, plain ? 0 : 4);
    esp_err_t err = ESP_ERR_NOT_FOUND;
    if (key) {
        const mp_action_t *a = &key->action;
        bool allowed = a->kind == MP_ACTION_TAP && a->modifiers == (plain ? 0 : 2) &&
                       a->key_count == 1 && a->keys[0] == 0x2c;
        if (!plain && a->kind == MP_ACTION_SEQUENCE && a->sequence.count == 4) {
            allowed = true;
            for (unsigned i = 0; i < 4; ++i) allowed &= a->sequence.steps[i].usage == shift_space[i].usage &&
                                                        a->sequence.steps[i].down == shift_space[i].down;
        }
        mp_ble_status_t ble;
        mp_ble_status(&ble);
        err = ESP_ERR_INVALID_STATE;
        if (allowed && mp_hid_ready() && !ble.enabled && !mp_system_msc_active() && !s_state.settings_open &&
            s_state.pressed == MP_BRIDGE_NONE && !s_state.hold_active) {
            *actual_kind = a->kind;
            if (tmp) { /* Parsed fixture; do not replace the live card configuration. */
                fire_locked(key);
                err = ESP_OK;
            } else if (p == current_index_locked()) {
                const mp_page_t *page = current_page_locked();
                mp_rect_t cell;
                if (mp_layout_cell(s_state.rotation, page->rows, page->cols, key->row, key->col, &cell)) {
                    int x = cell.x + cell.w / 2, y = cell.y + cell.h / 2;
                    if (touch_down_locked(x, y) == ((key->row << 8) | key->col)) {
                        touch_up_locked(x, y);
                        err = ESP_OK;
                    } else cancel_locked();
                }
            }
        }
    }
    unlock();
    mp_config_free(tmp);
    return err;
}
#endif

static int32_t touch_down_locked(int x, int y)
{
    if (s_state.settings_open) {
        return MP_BRIDGE_NONE;
    }
    const mp_page_t *page = current_page_locked();
    int32_t code = hit_test_locked(x, y);
    s_state.pressed = code;
    s_state.pending = MP_BRIDGE_NONE;
    if (page == NULL || code < 0) {
        return code;
    }
    const mp_key_t *key = mp_page_key_at(page, (uint8_t)(code >> 8), (uint8_t)(code & 0xFF));
    if (key == NULL) {
        return MP_BRIDGE_NONE;
    }
    mp_audio_play_key();
    if (key->action.kind == MP_ACTION_HOLD) {
        mp_hid_hold_press(&key->action);
        mp_ble_hold_press(&key->action);
        s_state.hold_active = true;
    } else {
        s_state.pending = code;
    }
    s_state.stats.touch_down++;
    return code;
}

static void touch_up_locked(int x, int y)
{
    if (s_state.settings_open) {
        return;
    }
    int32_t code = hit_test_locked(x, y);
    if (code == s_state.pressed && code >= 0) {
        const mp_page_t *page = current_page_locked();
        const mp_key_t *key =
            page != NULL ? mp_page_key_at(page, (uint8_t)(code >> 8), (uint8_t)(code & 0xFF)) : NULL;
        if (key != NULL && s_state.pending == code) {
            fire_locked(key);
        } else if (s_state.hold_active) {
            mp_hid_hold_release();
            mp_ble_hold_release();
            s_state.hold_active = false;
        }
    } else if (code == s_state.pressed) {
        switch (code) {
        case MP_BRIDGE_HISTORY_BACK:
            if (mp_history_back(&s_state.history)) page_changed_locked();
            break;
        case MP_BRIDGE_HISTORY_FORWARD:
            if (mp_history_forward(&s_state.history)) page_changed_locked();
            break;
        case MP_BRIDGE_NAV_GEAR:
            s_state.settings_open = true;
            s_state.settings_view = 0;
            s_state.settings_pressed = MP_BRIDGE_NONE;
            break;
        default:
            break;
        }
    } else {
        s_state.stats.touch_rejected++;
        cancel_locked();
        return;
    }
    s_state.pressed = MP_BRIDGE_NONE;
    s_state.pending = MP_BRIDGE_NONE;
}

/* ------------------------------------------------------------------ */
/* QuickJS namespace                                                   */
/* ------------------------------------------------------------------ */

static JSValue rect_value(JSContext *c, mp_rect_t r)
{
    JSValue a = JS_NewArray(c);
    int v[] = {r.x, r.y, r.w, r.h};
    for (unsigned i = 0; i < 4; ++i) JS_SetPropertyUint32(c, a, i, JS_NewInt32(c, v[i]));
    return a;
}

static void binding_key(JSContext *c, JSValue binding, unsigned index, uint8_t usage)
{
    const char *name = mp_usage_key_name(usage);
    char hex[8];
    if (!name) { snprintf(hex, sizeof(hex), "0x%02X", usage); name = hex; }
    JS_SetPropertyUint32(c, binding, index, JS_NewString(c, name));
}

/* The guest keeps an immutable page catalogue. Build it once per realm; page
 * commits afterwards are a signal change, not a native object/JSON rebuild. */
static JSValue js_config(JSContext *c, JSValueConst self, int argc, JSValueConst *argv)
{
    uint32_t arg = 0;
    if (argc && JS_ToUint32(c, &arg, argv[0])) return JS_EXCEPTION;
    lock();
    if (argc && (!s_state.config || arg >= mp_config_page_count(s_state.config))) {
        unlock(); return JS_UNDEFINED;
    }
    uint16_t page_index = argc ? (uint16_t)arg : current_index_locked();
    const mp_page_t *page = s_state.config ? mp_config_page(s_state.config, page_index) : NULL;
    int rot = s_state.rotation, w, h;
    mp_layout_viewport(rot, &w, &h);
    JSValue root = JS_NewObject(c), keys = JS_NewArray(c);
    if (!argc) {
        JS_SetPropertyStr(c, root, "generation", JS_NewUint32(c, s_state.generation));
        JS_SetPropertyStr(c, root, "width", JS_NewInt32(c, w));
        JS_SetPropertyStr(c, root, "height", JS_NewInt32(c, h));
    }
    JS_SetPropertyStr(c, root, "page", JS_NewInt32(c, page_index));
    JS_SetPropertyStr(c, root, "rows", JS_NewInt32(c, page ? page->rows : 0));
    JS_SetPropertyStr(c, root, "cols", JS_NewInt32(c, page ? page->cols : 0));
    mp_rect_t cell = {0}, track;
    if (page) mp_layout_cell(rot, page->rows, page->cols, 0, 0, &cell);
    JS_SetPropertyStr(c, root, "cell", rect_value(c, cell));
    if (!argc) {
        JS_SetPropertyStr(c, root, "gap", JS_NewInt32(c, MP_GAP_PX));
        mp_nav_layout_t nav;
        mp_layout_nav(rot, &nav);
        mp_layout_settings_slider(rot, &track);
        JS_SetPropertyStr(c, root, "counter", rect_value(c, nav.counter));
        JS_SetPropertyStr(c, root, "back", rect_value(c, nav.back));
        JS_SetPropertyStr(c, root, "wheel", rect_value(c, nav.wheel));
        JS_SetPropertyStr(c, root, "forward", rect_value(c, nav.forward));
        JS_SetPropertyStr(c, root, "gear", rect_value(c, nav.gear));
        JS_SetPropertyStr(c, root, "wheelSlots", JS_NewInt32(c, nav.wheel_slots));
        JS_SetPropertyStr(c, root, "wheelPitch", JS_NewInt32(c, nav.wheel_pitch));
        JS_SetPropertyStr(c, root, "track", rect_value(c, track));
        JSValue controls = JS_NewObject(c);
        for (unsigned i = MP_SETTINGS_SLIDER; i <= MP_SETTINGS_WIFI; ++i) {
            mp_rect_t r;
            if (mp_layout_settings_rect(rot, i, &r)) JS_SetPropertyUint32(c, controls, i, rect_value(c, r));
        }
        JS_SetPropertyStr(c, root, "controls", controls);
        JSValue pages = JS_NewArray(c);
        unsigned count = s_state.config ? mp_config_page_count(s_state.config) : 0;
        for (unsigned i = 0; i < count; ++i) {
            const mp_page_t *p = mp_config_page(s_state.config, i);
            JSValue entry = JS_NewObject(c);
            JS_SetPropertyStr(c, entry, "id", JS_NewString(c, p->id));
            JS_SetPropertyStr(c, entry, "title", JS_NewString(c, p->title));
            JS_SetPropertyStr(c, entry, "color",
                              p->has_color ? JS_NewUint32(c, p->color) : JS_NewInt32(c, -1));
            const char *mode = p->icon.mode == MP_ICON_ASCII ? "ascii"
                             : p->icon.mode == MP_ICON_IMAGE ? "image" : "default";
            JS_SetPropertyStr(c, entry, "iconMode", JS_NewString(c, mode));
            char letter[2] = { p->icon.value, 0 };
            JS_SetPropertyStr(c, entry, "iconValue", JS_NewString(c, letter));
            JS_SetPropertyStr(c, entry, "iconPath", JS_NewString(c, p->icon.path));
            JS_SetPropertyUint32(c, pages, i, entry);
        }
        JS_SetPropertyStr(c, root, "pages", pages);
        const mp_navigation_t *n = mp_config_navigation(s_state.config);
        JSValue drawer = JS_NewObject(c), targets = JS_NewArray(c);
        JS_SetPropertyStr(c, drawer, "rows", JS_NewInt32(c, n ? n->rows : 2));
        JS_SetPropertyStr(c, drawer, "cols", JS_NewInt32(c, n ? n->cols : 4));
        for (unsigned i = 0; n && i < n->count; ++i)
            JS_SetPropertyUint32(c, targets, i, JS_NewUint32(c, n->targets ? n->targets[i] : i));
        JS_SetPropertyStr(c, drawer, "targets", targets);
        JS_SetPropertyStr(c, root, "navigation", drawer);
    }
    for (unsigned i = 0; page && i < page->key_count; ++i) {
        const mp_key_t *key = &page->keys[i];
        const mp_action_t *a = &key->action;
        JSValue entry = JS_NewObject(c), binding = JS_NewArray(c);
        JS_SetPropertyStr(c, entry, "row", JS_NewInt32(c, key->row));
        JS_SetPropertyStr(c, entry, "col", JS_NewInt32(c, key->col));
        JS_SetPropertyStr(c, entry, "label", JS_NewString(c, key->label));
        JS_SetPropertyStr(c, entry, "highlight", JS_NewBool(c, key->highlight));
        JS_SetPropertyStr(c, entry, "kind", JS_NewString(c, mp_action_kind_name(a->kind)));
        unsigned j = 0;
        if (a->kind == MP_ACTION_GOTO) {
            const mp_page_t *target = mp_config_page(s_state.config, a->target_page);
            JS_SetPropertyUint32(c, binding, j++, JS_NewString(c, target ? target->title : ""));
        } else if (a->kind == MP_ACTION_CONSUMER) {
            const char *name = mp_usage_consumer_name(a->consumer);
            JS_SetPropertyUint32(c, binding, j++, JS_NewString(c, name ? name : "Media"));
        } else if (a->kind == MP_ACTION_SEQUENCE) {
            unsigned n = 0;
            while (n < a->sequence.count && a->sequence.steps[n].down) ++n;
            bool chord = true;
            for (unsigned k = n; k < a->sequence.count; ++k) chord &= !a->sequence.steps[k].down;
            if (chord) {
                for (unsigned k = 0; k < n; ++k) binding_key(c, binding, j++, a->sequence.steps[k].usage);
            } else {
                char hint[20];
                snprintf(hint, sizeof(hint), "SEQ (%u)", (unsigned)a->sequence.count);
                JS_SetPropertyUint32(c, binding, j++, JS_NewString(c, hint));
            }
        } else {
            for (unsigned bit = 0; bit < 8; ++bit) if (a->modifiers & (1u << bit))
                binding_key(c, binding, j++, 0xe0 + bit);
            for (unsigned k = 0; k < a->key_count; ++k) binding_key(c, binding, j++, a->keys[k]);
        }
        JS_SetPropertyStr(c, entry, "binding", binding);
        JS_SetPropertyUint32(c, keys, i, entry);
    }
    JS_SetPropertyStr(c, root, "keys", keys);
    unlock();
    return root;
}

static JSValue js_icon(JSContext *c, JSValueConst self, int argc, JSValueConst *argv)
{
    (void)self;
    if (argc < 1 || mp_system_msc_active()) {
        return JS_UNDEFINED;
    }
    size_t path_length = 0;
    const char *path = JS_ToCStringLen(c, &path_length, argv[0]);
    if (path == NULL) {
        return JS_EXCEPTION;
    }
    if (path_length == 0 || path_length > MP_MAX_ICON_PATH_BYTES) {
        JS_FreeCString(c, path);
        return JS_UNDEFINED;
    }
    mp_image_t image;
    char error[192] = "";
    esp_err_t err = mp_image_load_icon(path, &image, error, sizeof(error));
    if(err==ESP_OK) mp_drawer_remember_icon(path,image.rgba,image.width,image.height);
    JS_FreeCString(c, path);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "custom icon unavailable: %s", error);
        return JS_UNDEFINED;
    }
    JSValue root = JS_NewObject(c);
    JS_SetPropertyStr(c, root, "width", JS_NewUint32(c, image.width));
    JS_SetPropertyStr(c, root, "height", JS_NewUint32(c, image.height));
    JSValue pixels = JS_NewArrayBufferCopy(c, image.rgba, (size_t)image.width * image.height * 4);
    mp_image_free(&image);
    JS_SetPropertyStr(c, root, "rgba", pixels);
    return root;
}

static JSValue js_select_page(JSContext *c, JSValueConst self, int argc, JSValueConst *argv)
{
    int32_t target;
    uint32_t generation;
    if (argc < 2 || JS_ToInt32(c, &target, argv[0]) || JS_ToUint32(c, &generation, argv[1])) return JS_FALSE;
    lock();
    bool ok = !s_state.settings_open && s_state.pressed == MP_BRIDGE_WHEEL &&
              generation == s_state.generation && s_state.config && target >= 0 &&
              target < mp_config_page_count(s_state.config);
    if (ok) { visit_page_locked((uint16_t)target); cancel_locked(); }
    unlock();
    return JS_NewBool(c, ok);
}

/* Wheel commits require a live wheel contact; drawer commits can only name a
 * shortcut in the currently open modal and the same configuration generation. */
static JSValue js_drawer(JSContext *c, JSValueConst self, int argc, JSValueConst *argv)
{
    int32_t command; uint32_t gen;
    if (argc != 2 || JS_ToInt32(c, &command, argv[0]) || JS_ToUint32(c, &gen, argv[1])) return JS_FALSE;
    lock();
    bool ok = !s_state.settings_open && gen == s_state.generation && s_state.config &&
              s_state.pressed == MP_BRIDGE_NONE && !s_state.hold_active;
    const mp_navigation_t *n = mp_config_navigation(s_state.config);
    if (ok && command == -2) {
        ok = mp_display_drawer_target(true,s_state.config,current_index_locked(),s_state.rotation);
        if(ok) s_state.drawer_open=true;
    } else if (ok && command == -1) {
        mp_display_drawer_target(false,s_state.config,current_index_locked(),s_state.rotation);s_state.drawer_open=false;
    }
    else if (ok && s_state.drawer_open && command >= 0 && command < n->count) {
        mp_display_drawer_target(false,s_state.config,current_index_locked(),s_state.rotation);
        visit_page_locked(n->targets ? n->targets[command] : (uint16_t)command);
        s_state.drawer_open = false;
    } else ok = false;
    unlock(); return JS_NewBool(c, ok);
}

static JSValue js_drawer_paint(JSContext *c,JSValueConst self,int argc,JSValueConst *argv)
{
    int32_t sheet,press;
    if (argc!=2 || JS_ToInt32(c,&sheet,argv[0]) || JS_ToInt32(c,&press,argv[1])) return JS_EXCEPTION;
    mp_display_drawer_sheet(sheet); mp_display_drawer_press(press); return JS_UNDEFINED;
}
static JSValue js_drawer_settled(JSContext *c,JSValueConst self,int argc,JSValueConst *argv) {
    return JS_NewBool(c,mp_display_drawer_settled());
}
static JSValue js_now_ms(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    return JS_NewFloat64(ctx, (double)esp_timer_get_time() / 1000.0);
}

static JSValue js_state(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)this_val;
    (void)argc;
    (void)argv;
    lock();
    /* The UI realm is recreated on config changes; selectPage checks the full
     * generation separately. Keep all 16 page bits in the fast frame poll. */
    uint32_t bits = current_index_locked();
    if (mp_history_can_back(&s_state.history)) bits |= 1u << 16;
    if (mp_history_can_forward(&s_state.history)) bits |= 1u << 17;
    if (s_state.usb) {
        bits |= 1u << 24;
    }
    if (s_state.error) {
        bits |= 1u << 25;
    }
    mp_system_status_t system;
    mp_system_status(&system);
    if (system.msc) {
        bits |= 1u << 27;
    }
    if (s_state.drawer_open) bits |= 1u << 30;
    if (s_state.settings_open) bits |= 1u << 29;
    if (system.busy) {
        bits |= 1u << 28;
    }
    const mp_page_t *page = current_page_locked();
    if (page != NULL && page->rows * page->cols == 0) {
        bits |= 1u << 26;
    }
    unlock();
    return JS_NewInt32(ctx, (int32_t)bits);
}

static JSValue js_touch(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)this_val;
    if (argc < 3) {
        return JS_NewInt32(ctx, MP_BRIDGE_NONE);
    }
    int32_t phase = 0;
    int32_t x = 0;
    int32_t y = 0;
    JS_ToInt32(ctx, &phase, argv[0]);
    JS_ToInt32(ctx, &x, argv[1]);
    JS_ToInt32(ctx, &y, argv[2]);
    int32_t result = MP_BRIDGE_NONE;
    lock();
    switch (phase) {
    case 0:
        result = touch_down_locked(x, y);
        break;
    case 1:
        touch_up_locked(x, y);
        break;
    case 3:
        if (s_state.pressed != MP_BRIDGE_WHEEL && hit_test_locked(x, y) != s_state.pressed) cancel_locked();
        result = s_state.pressed;
        break;
    default:
        cancel_locked();
        break;
    }
    unlock();
    return JS_NewInt32(ctx, result);
}

static void settings_action_locked(int32_t control)
{
    mp_system_status_t status;
    mp_system_status(&status);
    if (status.busy && control != MP_SETTINGS_CLOSE && control != MP_SETTINGS_MSC) return;
    if (status.msc && (control == MP_SETTINGS_SAVE || control == MP_SETTINGS_LOAD)) return;
    switch (control) {
    case MP_SETTINGS_SLIDER:
        break;
    case MP_SETTINGS_MSC:
        mp_system_request_msc(!mp_system_msc_active());
        break;
    case MP_SETTINGS_SAVE:
        s_state.request = MP_BRIDGE_REQUEST_SAVE;
        break;
    case MP_SETTINGS_LOAD:
        if (s_state.request != MP_BRIDGE_REQUEST_NONE) break;
        s_state.settings_view = 3;
        s_state.files_scanning = true;
        s_state.request = MP_BRIDGE_REQUEST_LIST;
        break;
    case MP_SETTINGS_BLE:
        s_state.settings_view = 1;
        break;
    case MP_SETTINGS_WIFI:
        s_state.settings_view = 2;
        mp_wifi_request_scan();
        break;
    case MP_SETTINGS_CLOSE:
        if (s_state.settings_view != 0) {
            s_state.settings_view = 0;
        } else {
            s_state.settings_open = false;
        }
        break;
    default:
        break;
    }
}

static int32_t settings_touch(int32_t phase, int32_t x, int32_t y)
{
    int32_t result = MP_BRIDGE_NONE;
    lock();
    if (!s_state.settings_open) {
        unlock();
        return MP_BRIDGE_NONE;
    }
    const int rotation = (int)s_state.rotation;
    switch (phase) {
    case 0:
        result = mp_layout_settings_hit(rotation, x, y);
        s_state.settings_pressed = result;
        s_state.settings_dragging = result == MP_SETTINGS_SLIDER;
        if (s_state.settings_dragging) {
            mp_system_set_brightness((uint8_t)mp_layout_settings_percent(rotation, x));
        }
        break;
    case 3: /* move */
        if (s_state.settings_dragging) {
            mp_system_set_brightness((uint8_t)mp_layout_settings_percent(rotation, x));
        }
        break;
    case 1: {
        int32_t control = mp_layout_settings_hit(rotation, x, y);
        if (s_state.settings_dragging) {
            mp_system_set_brightness((uint8_t)mp_layout_settings_percent(rotation, x));
        } else if (control == s_state.settings_pressed && control >= 0) {
            settings_action_locked(control);
        }
        s_state.settings_pressed = MP_BRIDGE_NONE;
        s_state.settings_dragging = false;
        break;
    }
    default:
        s_state.settings_pressed = MP_BRIDGE_NONE;
        s_state.settings_dragging = false;
        break;
    }
    unlock();
    return result;
}

static JSValue js_settings_touch(JSContext *ctx, JSValueConst this_val, int argc,
                                 JSValueConst *argv)
{
    (void)this_val;
    if (argc < 3) {
        return JS_NewInt32(ctx, MP_BRIDGE_NONE);
    }
    int32_t phase = 0;
    int32_t x = 0;
    int32_t y = 0;
    JS_ToInt32(ctx, &phase, argv[0]);
    JS_ToInt32(ctx, &x, argv[1]);
    JS_ToInt32(ctx, &y, argv[2]);
    return JS_NewInt32(ctx, settings_touch(phase, x, y));
}

#ifdef MP_HIL_SETTINGS
/* Only named settings controls, never keyboard HID input. The test goes
 * through the same down/up hit-testing as a finger in the open settings UI. */
esp_err_t mp_bridge_test_settings(int control)
{
    mp_rect_t r;
    lock();
    bool ready = s_state.settings_open && mp_layout_settings_rect(s_state.rotation, control, &r);
    unlock();
    if (!ready) return ESP_ERR_INVALID_STATE;
    int x = r.x + r.w / 2, y = r.y + r.h / 2;
    if (settings_touch(0, x, y) != control) return ESP_FAIL;
    settings_touch(1, x, y);
    return ESP_OK;
}
#endif

static JSValue wifi_value(JSContext *ctx, bool include_aps)
{
    mp_wifi_status_t status;
    mp_wifi_ap_info_t aps[MP_WIFI_MAX_APS];
    mp_wifi_snapshot(&status, aps, MP_WIFI_MAX_APS);
    JSValue obj = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, obj, "state", JS_NewInt32(ctx, status.state));
    JS_SetPropertyStr(ctx, obj, "revision", JS_NewUint32(ctx, status.revision));
    JS_SetPropertyStr(ctx, obj, "started", JS_NewBool(ctx, status.started));
    JS_SetPropertyStr(ctx, obj, "scanning", JS_NewBool(ctx, status.scanning));
    JS_SetPropertyStr(ctx, obj, "connected", JS_NewBool(ctx, status.connected));
    JS_SetPropertyStr(ctx, obj, "ssid", JS_NewString(ctx, status.ssid));
    JS_SetPropertyStr(ctx, obj, "ip", JS_NewString(ctx, status.ip));
    JS_SetPropertyStr(ctx, obj, "channel", JS_NewInt32(ctx, status.channel));
    JS_SetPropertyStr(ctx, obj, "reason", JS_NewInt32(ctx, status.last_reason));
    JSValue array = JS_NewArray(ctx);
    size_t count = include_aps ? status.ap_count : 0;
    for (size_t i = 0; i < count; ++i) {
        JSValue ap = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, ap, "ssid", JS_NewString(ctx, aps[i].ssid));
        JS_SetPropertyStr(ctx, ap, "rssi", JS_NewInt32(ctx, aps[i].rssi));
        JS_SetPropertyStr(ctx, ap, "channel", JS_NewInt32(ctx, aps[i].channel));
        JS_SetPropertyStr(ctx, ap, "auth", JS_NewUint32(ctx, aps[i].authmode));
        JS_SetPropertyUint32(ctx, array, i, ap);
    }
    JS_SetPropertyStr(ctx, obj, "aps", array);
    return obj;
}

static JSValue js_settings(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)this_val;
    (void)argc;
    (void)argv;
    mp_system_status_t status;
    mp_system_status(&status);
    mp_ble_status_t ble;
    mp_ble_status(&ble);
    lock();
    uint8_t view = s_state.settings_view;
    JSValue obj = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, obj, "activeKey", JS_NewString(ctx, s_state.active_key));
    JS_SetPropertyStr(ctx, obj, "filesRevision", JS_NewUint32(ctx, s_state.files_revision));
    JS_SetPropertyStr(ctx, obj, "filesScanning", JS_NewBool(ctx, s_state.files_scanning));
    JS_SetPropertyStr(ctx, obj, "filesError", JS_NewInt32(ctx, s_state.files_error));
    JS_SetPropertyStr(ctx, obj, "fileCount", JS_NewUint32(ctx, s_state.profiles.count));
    unlock();
    JS_SetPropertyStr(ctx, obj, "brightness", JS_NewInt32(ctx, status.brightness));
    JS_SetPropertyStr(ctx, obj, "msc", JS_NewBool(ctx, status.msc));
    JS_SetPropertyStr(ctx, obj, "busy", JS_NewBool(ctx, status.busy));
    JS_SetPropertyStr(ctx, obj, "message", JS_NewString(ctx, status.message));
    JS_SetPropertyStr(ctx, obj, "view", JS_NewInt32(ctx, view));
    JSValue ble_obj = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, ble_obj, "state", JS_NewInt32(ctx, ble.state));
    JS_SetPropertyStr(ctx, ble_obj, "enabled", JS_NewBool(ctx, ble.enabled));
    JS_SetPropertyStr(ctx, ble_obj, "reports", JS_NewUint32(ctx, ble.reports));
    JS_SetPropertyStr(ctx, ble_obj, "errors", JS_NewUint32(ctx, ble.errors));
    JS_SetPropertyStr(ctx, obj, "ble", ble_obj);
    JS_SetPropertyStr(ctx, obj, "wifi", wifi_value(ctx, view == 2));
    JSValue json = JS_JSONStringify(ctx, obj, JS_UNDEFINED, JS_UNDEFINED);
    JS_FreeValue(ctx, obj);
    return json;
}

/* The directory is enumerated on the main task, never a render tick. Only
 * transfer the visible slice and re-check revision/index on activation. */
static JSValue js_files(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    uint32_t start, count, revision;
    if (argc != 3 || JS_ToUint32(ctx,&start,argv[0]) || JS_ToUint32(ctx,&count,argv[1]) ||
        JS_ToUint32(ctx,&revision,argv[2])) return JS_EXCEPTION;
    JSValue array = JS_NewArray(ctx);
    lock();
    if (s_state.settings_view == 3 && !s_state.files_scanning && revision == s_state.files_revision)
        for (size_t i = start; i < s_state.profiles.count && i - start < count && i - start < 32; ++i)
            JS_SetPropertyUint32(ctx,array,i-start,JS_NewString(ctx,s_state.profiles.keys[i]));
    unlock(); return array;
}
static JSValue js_choose_file(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    uint32_t index, revision;
    if (argc != 2 || JS_ToUint32(ctx,&index,argv[0]) || JS_ToUint32(ctx,&revision,argv[1])) return JS_FALSE;
    lock();
    bool ok = s_state.settings_open && s_state.settings_view == 3 && !s_state.files_scanning &&
        !s_state.files_error && s_state.request == MP_BRIDGE_REQUEST_NONE && !mp_system_msc_active() &&
        revision == s_state.files_revision && index < s_state.profiles.count;
    if (ok) {
        strcpy(s_state.requested_key, s_state.profiles.keys[index]);
        s_state.request = MP_BRIDGE_REQUEST_LOAD;
    }
    unlock(); return JS_NewBool(ctx,ok);
}

static JSValue js_settings_back(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)ctx;
    (void)this_val;
    (void)argc;
    (void)argv;
    lock();
    s_state.settings_view = 0;
    unlock();
    return JS_UNDEFINED;
}

static JSValue js_ble_set_active(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)this_val;
    const bool active = argc > 0 && JS_ToBool(ctx, argv[0]);
    return JS_NewInt32(ctx, mp_ble_set_active(active));
}

static JSValue js_wifi_scan(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)this_val;
    (void)argc;
    (void)argv;
    return JS_NewInt32(ctx, mp_wifi_request_scan());
}

static JSValue js_wifi_disconnect(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)this_val;
    (void)argc;
    (void)argv;
    return JS_NewInt32(ctx, mp_wifi_request_disconnect());
}

static JSValue js_wifi_connect(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)this_val;
    int32_t index = -1;
    if (argc < 2 || JS_ToInt32(ctx, &index, argv[0]) || index < 0) {
        return JS_NewInt32(ctx, ESP_ERR_INVALID_ARG);
    }
    size_t length = 0;
    const char *password = JS_ToCStringLen(ctx, &length, argv[1]);
    if (password == NULL) {
        return JS_EXCEPTION;
    }
    esp_err_t err = length >= 64 ? ESP_ERR_INVALID_SIZE : mp_wifi_request_connect((size_t)index, password);
    JS_FreeCString(ctx, password);
    return JS_NewInt32(ctx, err);
}

static JSValue js_brightness(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)this_val;
    (void)argc;
    (void)argv;
    return JS_NewInt32(ctx, (int32_t)mp_system_brightness());
}

static JSValue js_set_brightness(JSContext *ctx, JSValueConst this_val, int argc,
                                 JSValueConst *argv)
{
    (void)this_val;
    int32_t percent = 100;
    if (argc > 0) {
        JS_ToInt32(ctx, &percent, argv[0]);
    }
    mp_system_set_brightness((uint8_t)(percent < 0 ? 0 : percent));
    return JS_NewInt32(ctx, mp_system_brightness());
}

static JSValue js_msc(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)this_val;
    int32_t on = 0;
    if (argc > 0) {
        on = JS_ToBool(ctx, argv[0]);
    }
    mp_system_request_msc(on != 0);
    return JS_UNDEFINED;
}

static JSValue js_save_settings(JSContext *ctx, JSValueConst this_val, int argc,
                                JSValueConst *argv)
{
    (void)this_val;
    (void)argc;
    (void)argv;
    lock();
    s_state.request = MP_BRIDGE_REQUEST_SAVE;
    unlock();
    return JS_NewInt32(ctx, ESP_OK);
}

static JSValue js_load_settings(JSContext *ctx, JSValueConst this_val, int argc,
                                JSValueConst *argv)
{
    (void)this_val;
    (void)argc;
    (void)argv;
    lock();
    if (s_state.request == MP_BRIDGE_REQUEST_NONE) {
        strcpy(s_state.requested_key, s_state.active_key);
        s_state.request = MP_BRIDGE_REQUEST_LOAD;
    }
    unlock();
    return JS_NewInt32(ctx, ESP_OK);
}

static JSValue js_reload(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    (void)this_val;
    (void)argc;
    (void)argv;
    lock();
    if (s_state.request == MP_BRIDGE_REQUEST_NONE) {
        strcpy(s_state.requested_key, s_state.active_key);
        s_state.request = MP_BRIDGE_REQUEST_LOAD;
    }
    unlock();
    return JS_UNDEFINED;
}

void mp_bridge_install(void *js_context)
{
    JSContext *ctx = js_context;
    if (ctx == NULL) {
        return;
    }
    JSValue global = JS_GetGlobalObject(ctx);
    JSValue api = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, api, "config", JS_NewCFunction(ctx, js_config, "config", 0));
    JS_SetPropertyStr(ctx, api, "icon", JS_NewCFunction(ctx, js_icon, "icon", 1));
    JS_SetPropertyStr(ctx, api, "nowMs", JS_NewCFunction(ctx, js_now_ms, "nowMs", 0));
    JS_SetPropertyStr(ctx, api, "state", JS_NewCFunction(ctx, js_state, "state", 0));
    JS_SetPropertyStr(ctx, api, "selectPage", JS_NewCFunction(ctx, js_select_page, "selectPage", 2));
    JS_SetPropertyStr(ctx, api, "touch", JS_NewCFunction(ctx, js_touch, "touch", 3));
    JS_SetPropertyStr(ctx, api, "drawerPaint", JS_NewCFunction(ctx, js_drawer_paint, "drawerPaint", 2));
    JS_SetPropertyStr(ctx, api, "drawerSettled", JS_NewCFunction(ctx, js_drawer_settled, "drawerSettled", 0));
    JS_SetPropertyStr(ctx, api, "drawer", JS_NewCFunction(ctx, js_drawer, "drawer", 2));
    JS_SetPropertyStr(ctx, api, "reload", JS_NewCFunction(ctx, js_reload, "reload", 0));
    JS_SetPropertyStr(ctx, api, "settings", JS_NewCFunction(ctx, js_settings, "settings", 0));
    JS_SetPropertyStr(ctx, api, "files", JS_NewCFunction(ctx, js_files, "files", 3));
    JS_SetPropertyStr(ctx, api, "chooseFile", JS_NewCFunction(ctx, js_choose_file, "chooseFile", 2));
    JS_SetPropertyStr(ctx, api, "settingsBack", JS_NewCFunction(ctx, js_settings_back, "settingsBack", 0));
    JS_SetPropertyStr(ctx, api, "bleSetActive", JS_NewCFunction(ctx, js_ble_set_active, "bleSetActive", 1));
    JS_SetPropertyStr(ctx, api, "wifiScan", JS_NewCFunction(ctx, js_wifi_scan, "wifiScan", 0));
    JS_SetPropertyStr(ctx, api, "wifiConnect", JS_NewCFunction(ctx, js_wifi_connect, "wifiConnect", 2));
    JS_SetPropertyStr(ctx, api, "wifiDisconnect", JS_NewCFunction(ctx, js_wifi_disconnect, "wifiDisconnect", 0));
    JS_SetPropertyStr(ctx, api, "brightness",
                      JS_NewCFunction(ctx, js_brightness, "brightness", 0));
    JS_SetPropertyStr(ctx, api, "setBrightness",
                      JS_NewCFunction(ctx, js_set_brightness, "setBrightness", 1));
    JS_SetPropertyStr(ctx, api, "msc", JS_NewCFunction(ctx, js_msc, "msc", 1));
    JS_SetPropertyStr(ctx, api, "settingsTouch",
                      JS_NewCFunction(ctx, js_settings_touch, "settingsTouch", 3));
    JS_SetPropertyStr(ctx, api, "saveSettings",
                      JS_NewCFunction(ctx, js_save_settings, "saveSettings", 0));
    JS_SetPropertyStr(ctx, api, "loadSettings",
                      JS_NewCFunction(ctx, js_load_settings, "loadSettings", 0));
    JS_SetPropertyStr(ctx, global, "macropad", api);
    JS_FreeValue(ctx, global);
    ESP_LOGI(TAG, "macropad namespace installed");
}

/* ------------------------------------------------------------------ */
/* Host side                                                           */
/* ------------------------------------------------------------------ */

void mp_bridge_begin(mp_config *config, uint32_t generation)
{
    if (s_lock == NULL) {
        s_lock = xSemaphoreCreateMutex();
    }
    lock();
    s_state.drawer_open = s_state.settings_open = s_state.settings_dragging = false;
    s_state.settings_view = 0;
    s_state.config = config;
    s_state.generation = generation;
    mp_history_reset(&s_state.history, config != NULL ? mp_config_start_page(config) : 0);
    s_state.rotation = config != NULL ? mp_config_rotation(config) : 0;
    s_state.pressed = MP_BRIDGE_NONE;
    s_state.pending = MP_BRIDGE_NONE;
    s_state.hold_active = false;
    s_state.request = MP_BRIDGE_REQUEST_NONE;
    s_state.error = false;
    s_state.error_text[0] = '\0';
    unlock();
}

void mp_bridge_set_config(mp_config *config, uint32_t generation, const char *error)
{
    lock();
    mp_profile_list_free(&s_state.profiles);
    s_state.files_scanning = false; s_state.files_error = ESP_OK; ++s_state.files_revision;
    s_state.drawer_open = s_state.settings_open = s_state.settings_dragging = false;
    s_state.settings_view = 0;
    s_state.config = config;
    s_state.generation = generation;
    mp_history_reset(&s_state.history, config != NULL ? mp_config_start_page(config) : 0);
    s_state.rotation = config != NULL ? mp_config_rotation(config) : 0;
    s_state.pressed = MP_BRIDGE_NONE;
    s_state.pending = MP_BRIDGE_NONE;
    s_state.hold_active = false;
    s_state.request = MP_BRIDGE_REQUEST_NONE;
    s_state.error = error != NULL && error[0] != '\0';
    snprintf(s_state.error_text, sizeof(s_state.error_text), "%s", error != NULL ? error : "");
    unlock();
    mp_hid_release_all();
    mp_ble_release_all();
}

void mp_bridge_set_usb(bool ready)
{
    lock();
    s_state.usb = ready;
    unlock();
}

void mp_bridge_set_error(const char *error)
{
    lock();
    s_state.error = error != NULL && error[0] != '\0';
    snprintf(s_state.error_text, sizeof(s_state.error_text), "%s", error != NULL ? error : "");
    unlock();
}

void mp_bridge_set_rotation(uint16_t rotation)
{
    lock();
    if (s_state.rotation != rotation) {
        s_state.rotation = rotation;
        s_state.pressed = MP_BRIDGE_NONE;
        s_state.pending = MP_BRIDGE_NONE;
        s_state.hold_active = false;
    }
    unlock();
}

void mp_bridge_reset_page(void)
{
    lock();
    mp_history_reset(&s_state.history, s_state.config != NULL ? mp_config_start_page(s_state.config) : 0);
    s_state.pressed = MP_BRIDGE_NONE;
    s_state.pending = MP_BRIDGE_NONE;
    s_state.hold_active = false;
    unlock();
    mp_hid_release_all();
    mp_ble_release_all();
}

uint16_t mp_bridge_page(void)
{
    lock();
    uint16_t page = current_index_locked();
    unlock();
    return page;
}

void mp_bridge_active_profile(const char *key)
{
    lock(); snprintf(s_state.active_key, sizeof(s_state.active_key), "%s", key); unlock();
}
void mp_bridge_publish_profiles(mp_profile_list_t *list, esp_err_t status)
{
    lock();
    mp_profile_list_free(&s_state.profiles);
    s_state.profiles = *list; *list = (mp_profile_list_t){0};
    s_state.files_scanning = false; s_state.files_error = status; ++s_state.files_revision;
    unlock();
}
mp_bridge_request_t mp_bridge_take_request(char key[MP_PROFILE_KEY_MAX + 1])
{
    lock();
    mp_bridge_request_t request = s_state.request;
    const char *name = request == MP_BRIDGE_REQUEST_LOAD ? s_state.requested_key : s_state.active_key;
    strcpy(key, *name ? name : MP_PROFILE_LEGACY);
    s_state.request = MP_BRIDGE_REQUEST_NONE;
    unlock();
    return request;
}

void mp_bridge_stats(mp_bridge_stats_t *out)
{
    if (out == NULL) {
        return;
    }
    lock();
    *out = s_state.stats;
    unlock();
}
