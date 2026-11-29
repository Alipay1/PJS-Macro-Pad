/* Backlight and USB card-reader state. YAML storage stays in macropad_config;
 * transitions that touch USB or the SD bus run on the main loop, never in the
 * guest task. */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint8_t brightness;   /* percent, 10..100 */
    bool msc;             /* card handed to the USB host */
    bool busy;            /* a transition is pending or running */
    char message[96];
} mp_system_status_t;

void mp_system_note(const char *message);
void mp_system_init(void);

uint8_t mp_system_brightness(void);
void mp_system_set_brightness(uint8_t percent);

/* Requests the card-reader personality. mp_system_process performs it. */
void mp_system_request_msc(bool on);
/* before_exit must quiesce the old UI. Returns true iff it did so; the caller
 * then restarts either the updated deck or the previous one on failure. */
bool mp_system_process(bool (*before_exit)(void));
bool mp_system_msc_active(void);
void mp_system_status(mp_system_status_t *out);

#ifdef __cplusplus
}
#endif
