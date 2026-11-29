/* Native side of the PocketJS guest: the page state, the hit test that turns
 * touch coordinates into actions, and the `macropad` namespace the app calls.
 *
 * The guest never owns a key state: it reports a touch edge, this module checks
 * the edge against the live configuration and generation, and only then drives
 * the HID service. */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "mp_config.h"
#include "mp_profiles_store.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint32_t touch_down;   /* contacts accepted */
    uint32_t touch_rejected; /* stale generation or outside the grid */
    uint32_t actions;
} mp_bridge_stats_t;

typedef enum {
    MP_BRIDGE_REQUEST_NONE,
    MP_BRIDGE_REQUEST_LOAD,
    MP_BRIDGE_REQUEST_SAVE,
    MP_BRIDGE_REQUEST_LIST,
} mp_bridge_request_t;

/* Installs the current snapshot. The caller keeps ownership of `config` and
 * must not free it while the runtime may call the guest. */
void mp_bridge_begin(mp_config *config, uint32_t generation);
void mp_bridge_set_config(mp_config *config, uint32_t generation, const char *error);
void mp_bridge_set_usb(bool ready);
void mp_bridge_set_error(const char *error);
void mp_bridge_reset_page(void);

/* The rotation the display and the input source actually run with. It differs
 * from the configuration when display.rotation changed and the new value only
 * takes effect after a restart. */
void mp_bridge_set_rotation(uint16_t rotation);

/* Debug UART view selection; -1 opens settings. Never fires a key. */
esp_err_t mp_bridge_preview(int page);
#ifdef MP_BOARD_HIL
typedef struct {
    uint32_t generation, actions;
    uint16_t page, rotation;
    bool back, forward;
    char id[MP_MAX_PAGE_ID_BYTES + 1];
    mp_rect_t target;
} mp_nav_probe_t;
/* S: read state; B/F: history arrow; G: first goto to another page. */
esp_err_t mp_bridge_nav_probe(char op, mp_nav_probe_t *out);
#endif
#ifdef MP_HIL_KEY_CAPTURE
/* Fixed USB-only acceptance cases; no arbitrary key or coordinate injection. */
typedef enum { MP_TEST_ROUTE, MP_TEST_DIRECTION, MP_TEST_SEQUENCE } mp_route_test_t;
esp_err_t mp_bridge_route_info(int32_t *route_page, int32_t *previous_page);
esp_err_t mp_bridge_test_route(mp_route_test_t test, int32_t *actual_kind);
#endif
#ifdef MP_HIL_SETTINGS
esp_err_t mp_bridge_test_settings(int control);
#endif
bool mp_bridge_trace_ready(void);
uint16_t mp_bridge_page(void);
mp_bridge_request_t mp_bridge_take_request(char key[MP_PROFILE_KEY_MAX + 1]);
void mp_bridge_active_profile(const char *key);
/* Takes ownership of the freshly scanned list. */
void mp_bridge_publish_profiles(mp_profile_list_t *list, esp_err_t status);
void mp_bridge_stats(mp_bridge_stats_t *out);
#ifdef MP_BOARD_HIL
/* Read-only state or visible directory identity. */
void mp_bridge_ui_report(int file_index);
/* Restrict scripted coordinates to header, gear, open modal or settings; never deck keys. */
bool mp_bridge_ui_tap_allowed(int x, int y, uint64_t *epoch);
#endif

/* Called on the runtime task after the guest realm exists. */
void mp_bridge_install(void *js_context);

#ifdef __cplusplus
}
#endif
