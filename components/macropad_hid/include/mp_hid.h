/* USB HID + UAC2 microphone service: keyboard report ID 1 and consumer report
 * ID 2. A single sender task owns the key state and the report queue. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include "esp_err.h"
#include "mp_config.h"

/* Advertised to hosts over both USB and Bluetooth. */
#define MP_HID_PRODUCT_NAME "PJS Macro Pad"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t mp_hid_init(void);

/* Installs/uninstalls USB without touching the sender task. Card reader mode
 * keeps HID and UAC2 enabled and adds MSC to the composite descriptor. */
esp_err_t mp_hid_start(void);
esp_err_t mp_hid_start_composite(bool card_reader);
void mp_hid_stop(void);

/* Click: enqueue a complete tap chord or explicit down/up sequence by value. */
void mp_hid_tap(const mp_action_t *action);

/* Screen contact: press a chord, sequence or media key. The sender owns
 * the matching release until mp_hid_hold_release() or a neutral barrier. */
void mp_hid_hold_press(const mp_action_t *action);
void mp_hid_hold_release(void);

/* Media key: consumer report, then its zero report. */
void mp_hid_consumer(const mp_action_t *action);

/* Drop queued actions; enqueue a neutral keyboard+consumer barrier on the
 * HID sender before future actions. Does not wait for USB on the UI task. */
void mp_hid_release_all(void);

bool mp_hid_ready(void);
const uint8_t *mp_hid_report_map(size_t *length);

#ifdef __cplusplus
}
#endif
