#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

/* All sample writes (except posting a request) happen on the single UI runner. */
typedef struct {
    uint32_t interval, tick, guest, poll, fence, mirror, bytes, present_at;
    bool painted;
} mp_wheel_sample;
extern mp_wheel_sample *mp_wheel_sample_now;
void mp_wheel_trace_init(void);
esp_err_t mp_wheel_trace_request(void);
void mp_wheel_trace_before(void);
void mp_wheel_trace_after(int32_t status);
bool mp_wheel_trace_contact(bool real_contact, bool *down, int *x, int *y, uint16_t rotation);
#ifdef MP_BOARD_HIL
void mp_ui_hil_tap(int x, int y, bool profile);
void mp_nav_hil_command(char op);
bool mp_nav_hil_stale(void);
#endif
