#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MP_USB_AUDIO_SAMPLE_RATE 48000
#define MP_USB_AUDIO_FRAMES_PER_MS (MP_USB_AUDIO_SAMPLE_RATE / 1000)
/* One RX buffer in the board manager's default I2S DMA configuration. */
#define MP_USB_AUDIO_BLOCK_FRAMES (5 * MP_USB_AUDIO_FRAMES_PER_MS)

void mp_usb_audio_reset(void);
/* Zero while idle. Take the ID before a blocking codec read so a re-open
 * cannot publish the previous recording's samples into the new stream. */
unsigned mp_usb_audio_stream_id(void);
bool mp_usb_audio_streaming(void);
size_t mp_usb_audio_write_stereo(unsigned stream_id, const int16_t *samples, size_t frames);
