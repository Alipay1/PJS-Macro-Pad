#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MP_USB_AUDIO_SAMPLE_RATE 48000
#define MP_USB_AUDIO_FRAMES_PER_MS (MP_USB_AUDIO_SAMPLE_RATE / 1000)

void mp_usb_audio_reset(void);
bool mp_usb_audio_streaming(void);
size_t mp_usb_audio_write_stereo(const int16_t *samples, size_t frames);
