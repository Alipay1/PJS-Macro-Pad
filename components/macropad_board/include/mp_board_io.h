#pragma once
#include <stdint.h>
#include "esp_err.h"
void mp_backlight_init(uint8_t percent);
void mp_backlight_apply(uint8_t percent);
esp_err_t mp_button_start(void);
/* Borrowed pixels valid only inside callback; one finite, on-demand capture. */
typedef void (*mp_camera_frame_fn)(const void *pixels, size_t bytes, unsigned w, unsigned h, void *arg);
esp_err_t mp_camera_capture(mp_camera_frame_fn consume, void *arg);
typedef void (*mp_uart_line_fn)(char *line, size_t len);
esp_err_t mp_uart_start(mp_uart_line_fn consume);
