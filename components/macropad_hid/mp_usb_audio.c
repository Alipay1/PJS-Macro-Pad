#include "mp_usb_audio.h"

#include <math.h>
#include <stdatomic.h>

#include "tusb.h"
#include "class/audio/audio_device.h"

/* Cover the worker's idle poll and the first DMA completion (5 ms each). */
#define MP_AUDIO_PRIME_MS 12
#define MP_GAIN_UNITY (1 << 15)
_Static_assert(CFG_TUD_AUDIO_FUNC_1_EP_IN_SW_BUF_SZ >= 3 * MP_USB_AUDIO_BLOCK_FRAMES * sizeof(int16_t),
               "USB microphone FIFO must absorb I2S bursts around its half-full target");

static atomic_uint s_stream_id;
static atomic_int s_gain_q15 = MP_GAIN_UNITY;
static bool s_mute[2];
static int16_t s_volume[2];
static uint32_t s_sample_rate = MP_USB_AUDIO_SAMPLE_RATE;
static uint8_t s_clock_valid = 1;

static void update_gain(void)
{
    int32_t attenuation = (int32_t)s_volume[0] + s_volume[1];
    if (attenuation < -60 * 256) {
        attenuation = -60 * 256;
    } else if (attenuation > 0) {
        attenuation = 0;
    }
    /* Publish mute and gain together. At 0 dB, preserve all 16 PCM bits. */
    s_gain_q15 = (s_mute[0] || s_mute[1]) ? 0 :
        (int32_t)(powf(10.0f, (float)attenuation / (20.0f * 256.0f)) * MP_GAIN_UNITY);
}

void mp_usb_audio_reset(void)
{
    s_stream_id = 0;
    s_mute[0] = s_mute[1] = false;
    s_volume[0] = s_volume[1] = 0;
    update_gain();
}

unsigned mp_usb_audio_stream_id(void)
{
    unsigned id = s_stream_id;
    return id && tud_ready() ? id : 0;
}

bool mp_usb_audio_streaming(void)
{
    return mp_usb_audio_stream_id() != 0;
}

size_t mp_usb_audio_write_stereo(unsigned stream_id, const int16_t *samples, size_t frames)
{
    if (!stream_id || !samples || !frames || frames > MP_USB_AUDIO_BLOCK_FRAMES) {
        return 0;
    }
    int16_t mono[MP_USB_AUDIO_BLOCK_FRAMES];
    const int32_t gain = s_gain_q15;
    /* Board slots are FC,RE: microphone on the left, DAC reference on the right. */
    for (size_t i = 0; i < frames; ++i) {
        mono[i] = (int16_t)((samples[i * 2] * gain) >> 15);
    }
    if (stream_id != mp_usb_audio_stream_id()) return 0;
    return tud_audio_write(mono, frames * sizeof(mono[0])) / sizeof(mono[0]);
}

bool tud_audio_set_itf_cb(uint8_t rhport, tusb_control_request_t const *request)
{
    (void)rhport;
    static unsigned next_id; /* Only the TinyUSB task opens streams. */
    s_stream_id = 0;
    if (request->wValue == 0) return true;
    TU_VERIFY(request->wValue == 1 && tud_audio_clear_ep_in_ff());
    const int16_t silence[MP_USB_AUDIO_FRAMES_PER_MS] = {0};
    for (unsigned i = 0; i < MP_AUDIO_PRIME_MS; ++i) {
        TU_VERIFY(tud_audio_write(silence, sizeof(silence)) == sizeof(silence));
    }
    if (++next_id == 0) ++next_id;
    s_stream_id = next_id;
    return true;
}

bool tud_audio_set_itf_close_ep_cb(uint8_t rhport, tusb_control_request_t const *request)
{
    (void)rhport;
    (void)request;
    s_stream_id = 0;
    return true;
}

bool tud_audio_set_req_entity_cb(uint8_t rhport, tusb_control_request_t const *request, uint8_t *buffer)
{
    (void)rhport;
    TU_VERIFY(request->bRequest == AUDIO20_CS_REQ_CUR);
    const uint8_t channel = TU_U16_LOW(request->wValue);
    const uint8_t control = TU_U16_HIGH(request->wValue);
    const uint8_t entity = TU_U16_HIGH(request->wIndex);
    TU_VERIFY(entity == 2 && channel < 2);
    if (control == AUDIO20_FU_CTRL_MUTE) {
        TU_VERIFY(request->wLength == sizeof(audio20_control_cur_1_t));
        s_mute[channel] = ((audio20_control_cur_1_t const *)buffer)->bCur != 0;
    } else if (control == AUDIO20_FU_CTRL_VOLUME) {
        TU_VERIFY(request->wLength == sizeof(audio20_control_cur_2_t));
        s_volume[channel] = ((audio20_control_cur_2_t const *)buffer)->bCur;
    } else {
        return false;
    }
    update_gain();
    return true;
}

bool tud_audio_get_req_entity_cb(uint8_t rhport, tusb_control_request_t const *request)
{
    const uint8_t channel = TU_U16_LOW(request->wValue);
    const uint8_t control = TU_U16_HIGH(request->wValue);
    const uint8_t entity = TU_U16_HIGH(request->wIndex);
    if (entity == 1 && control == AUDIO20_TE_CTRL_CONNECTOR) {
        audio20_desc_channel_cluster_t connector = {
            .bNrChannels = 1,
            .bmChannelConfig = AUDIO20_CHANNEL_CONFIG_NON_PREDEFINED,
            .iChannelNames = 0,
        };
        return tud_audio_buffer_and_schedule_control_xfer(rhport, request, &connector, sizeof(connector));
    }
    if (entity == 2 && channel < 2) {
        if (control == AUDIO20_FU_CTRL_MUTE && request->bRequest == AUDIO20_CS_REQ_CUR) {
            return tud_control_xfer(rhport, request, &s_mute[channel], sizeof(s_mute[channel]));
        }
        if (control == AUDIO20_FU_CTRL_VOLUME) {
            if (request->bRequest == AUDIO20_CS_REQ_CUR) {
                return tud_control_xfer(rhport, request, &s_volume[channel], sizeof(s_volume[channel]));
            }
            if (request->bRequest == AUDIO20_CS_REQ_RANGE) {
                audio20_control_range_2_n_t(1) range = {
                    .wNumSubRanges = 1,
                    .subrange[0] = { .bMin = -60 * 256, .bMax = 0, .bRes = 256 },
                };
                return tud_audio_buffer_and_schedule_control_xfer(rhport, request, &range, sizeof(range));
            }
        }
        return false;
    }
    if (entity == 4) {
        if (control == AUDIO20_CS_CTRL_SAM_FREQ) {
            if (request->bRequest == AUDIO20_CS_REQ_CUR) {
                return tud_audio_buffer_and_schedule_control_xfer(rhport, request, &s_sample_rate, sizeof(s_sample_rate));
            }
            if (request->bRequest == AUDIO20_CS_REQ_RANGE) {
                audio20_control_range_4_n_t(1) range = {
                    .wNumSubRanges = 1,
                    .subrange[0] = {
                        .bMin = MP_USB_AUDIO_SAMPLE_RATE,
                        .bMax = MP_USB_AUDIO_SAMPLE_RATE,
                        .bRes = 0,
                    },
                };
                return tud_audio_buffer_and_schedule_control_xfer(rhport, request, &range, sizeof(range));
            }
        } else if (control == AUDIO20_CS_CTRL_CLK_VALID && request->bRequest == AUDIO20_CS_REQ_CUR) {
            return tud_control_xfer(rhport, request, &s_clock_valid, sizeof(s_clock_valid));
        }
    }
    return false;
}
