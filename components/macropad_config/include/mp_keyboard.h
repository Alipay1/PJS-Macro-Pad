/* Keyboard report transitions shared by the YAML validator and both HID workers. */
#pragma once

#include "mp_config.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { MP_EDGE_OK, MP_EDGE_ALREADY_DOWN, MP_EDGE_NOT_DOWN, MP_EDGE_FULL } mp_edge_result_t;
/* edge.usage has already passed the HID keyboard usage lookup. */
mp_edge_result_t mp_keyboard_apply(uint8_t report[MP_KEYBOARD_REPORT_SIZE], mp_key_edge_t edge);

/* Touch drives DOWN and UP separately for tap, hold and sequence. CLICK
 * remains available for a programmatic one-shot tap or sequence. */
typedef enum { MP_KEY_CLICK, MP_KEY_HOLD_DOWN, MP_KEY_HOLD_UP } mp_key_gesture_t;
/* The transport consumes the report before returning; false aborts the rest
 * of the gesture. The sender owns recovery to neutral on failure/cancel. */
typedef bool (*mp_keyboard_emit_t)(void *ctx, uint8_t report[MP_KEYBOARD_REPORT_SIZE]);
bool mp_keyboard_play(const mp_action_t *action, mp_key_gesture_t gesture,
                      mp_keyboard_emit_t emit, void *ctx);

/* Leave the host a processing interval between changes, particularly between
 * the ordinary key's break and the modifier's break in release-driven apps. */
#define MP_KEYBOARD_EDGE_INTERVAL_MS 15

#ifdef __cplusplus
}
#endif
