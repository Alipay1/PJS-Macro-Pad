/* tools/check_usb_audio.py supplies the linked descriptors and TinyUSB flags.
 * Only EP0 and the USB controller are simulated; the audio class and FIFO are real. */
#include <assert.h>
#include <stdio.h>
#include "tusb.h"
#include "device/usbd_pvt.h"
#include "mp_usb_audio.h"
#include "mic_descriptors.h"

static uint8_t control[64];
static tusb_speed_t speed;
static bool suspended;
static unsigned silence, played, packets;

uint8_t *usbd_get_ctrl_buf(void) { return control; }
bool tud_mounted(void) { return true; }
bool tud_suspended(void) { return suspended; }
tusb_speed_t tud_speed_get(void) { return speed; }
bool tud_control_status(uint8_t port, const tusb_control_request_t *req) { return true; }
bool tud_control_xfer(uint8_t port, const tusb_control_request_t *req, void *buf, uint16_t len)
{
    assert(buf == control && len <= sizeof(control));
    return true;
}
bool usbd_edpt_iso_alloc(uint8_t port, uint8_t ep, uint16_t size)
{
    assert(ep == 0x83 && size == (speed == TUSB_SPEED_FULL ? 98 : 14));
    return true;
}
bool usbd_edpt_iso_activate(uint8_t port, const tusb_desc_endpoint_t *ep)
{
    assert(ep->bInterval == 1 && ep->bmAttributes.xfer == TUSB_XFER_ISOCHRONOUS);
    return usbd_edpt_iso_alloc(port, ep->bEndpointAddress, tu_edpt_packet_size(ep));
}
void usbd_edpt_clear_stall(uint8_t port, uint8_t ep) { assert(ep == 0x83); }

static int16_t sample(unsigned i) { return (int16_t)((int)i - 32768); }

bool usbd_edpt_xfer(uint8_t port, uint8_t ep, uint8_t *data, uint16_t bytes, bool isr)
{
    assert(ep == 0x83);
    if (!isr) return bytes == 0; /* Initial ZLP scheduled by SET_INTERFACE. */
    const unsigned nominal = speed == TUSB_SPEED_FULL ? 96 : 12;
    assert(bytes >= nominal - 2 && bytes <= nominal + 2 && bytes % 2 == 0);
    ++packets;
    for (unsigned i = 0; i < bytes; i += 2) {
        int16_t value = (int16_t)tu_unaligned_read16(data + i);
        if (silence) {
            assert(value == 0);
            --silence;
        } else {
            assert(value == sample(played));  /* Detect drops, repeats and DAC loopback. */
            ++played;
        }
    }
    return true;
}

static void select_alt(uint8_t ac, uint8_t alt)
{
    tusb_control_request_t req = {.bmRequestType = 0x01, .bRequest = TUSB_REQ_SET_INTERFACE,
                                  .wIndex = ac + 1, .wValue = alt};
    assert(audiod_control_xfer_cb(0, CONTROL_STAGE_SETUP, &req));
    assert(mp_usb_audio_streaming() == (alt == 1));
}

static void run(const uint8_t *desc, size_t len, uint8_t ac, tusb_speed_t bus_speed)
{
    speed = bus_speed;
    audiod_init();
    mp_usb_audio_reset();
    assert(!mp_usb_audio_streaming());
    assert(audiod_open(0, (const tusb_desc_interface_t *)desc, len) == len);
    tusb_control_request_t clock = {.bmRequestType = 0xa1, .bRequest = AUDIO20_CS_REQ_RANGE,
        .wIndex = 0x0400 | ac, .wValue = AUDIO20_CS_CTRL_SAM_FREQ << 8, .wLength = 14};
    assert(audiod_control_xfer_cb(0, CONTROL_STAGE_SETUP, &clock));
    assert(tu_unaligned_read16(control) == 1 && tu_unaligned_read32(control + 2) == 48000 &&
           tu_unaligned_read32(control + 6) == 48000 && tu_unaligned_read32(control + 10) == 0);
    clock.bRequest = AUDIO20_CS_REQ_CUR;
    clock.wLength = 4;
    assert(audiod_control_xfer_cb(0, CONTROL_STAGE_SETUP, &clock));
    assert(tu_unaligned_read32(control) == 48000);
    select_alt(ac, 1);
    const unsigned stream = mp_usb_audio_stream_id();
    tu_fifo_t *fifo = tud_audio_get_ep_in_ff();
    silence = tu_fifo_count(fifo) / 2;
    played = packets = 0;
    unsigned produced = 0;
    int16_t pcm[240 * 2];
    /* Exercise both extremes of the idle poll delay, then 5 ms I2S bursts. */
    const unsigned start_ms = ac == 1 ? 5 : 10;
    for (unsigned ms = 0; ms < 1000; ++ms) {
        if (ms >= start_ms && ms % 5 == 0) {
            for (unsigned i = 0; i < 240; ++i) {
                pcm[2 * i] = sample(produced++);
                pcm[2 * i + 1] = -12345;
            }
            assert(tu_fifo_remaining(fifo) >= 480);
            assert(mp_usb_audio_write_stereo(stream, pcm, 240) == 240);
        }
        for (unsigned i = 0; i < (speed == TUSB_SPEED_FULL ? 1 : 8); ++i)
            assert(audiod_xfer_isr(0, 0x83, XFER_RESULT_SUCCESS, 0));
    }
    assert(packets == (speed == TUSB_SPEED_FULL ? 1000 : 8000));
    assert(played > 47000 && played + tu_fifo_count(fifo) / 2 == produced);
    suspended = true;
    assert(!mp_usb_audio_streaming() && !mp_usb_audio_write_stereo(stream, pcm, 240));
    suspended = false;
    select_alt(ac, 0);
    assert(!mp_usb_audio_write_stereo(stream, pcm, 240));
    select_alt(ac, 1);
    assert(!mp_usb_audio_write_stereo(stream, pcm, 240)); /* Old read after re-open. */
    tusb_control_request_t mute = {.bmRequestType = 0x21, .bRequest = AUDIO20_CS_REQ_CUR,
        .wIndex = 0x0200 | ac, .wValue = AUDIO20_FU_CTRL_MUTE << 8, .wLength = 1};
    assert(audiod_control_xfer_cb(0, CONTROL_STAGE_SETUP, &mute));
    control[0] = 1;
    assert(audiod_control_xfer_cb(0, CONTROL_STAGE_DATA, &mute));
    assert(tud_audio_clear_ep_in_ff());
    assert(mp_usb_audio_write_stereo(mp_usb_audio_stream_id(), pcm, 240) == 240);
    assert(tu_fifo_read_n(fifo, pcm, 480) == 480);
    for (unsigned i = 0; i < 240; ++i) assert(pcm[i] == 0);
    assert(audiod_control_xfer_cb(0, CONTROL_STAGE_SETUP, &mute));
    control[0] = 0;
    assert(audiod_control_xfer_cb(0, CONTROL_STAGE_DATA, &mute));
    tusb_control_request_t volume = {.bmRequestType = 0x21, .bRequest = AUDIO20_CS_REQ_CUR,
        .wIndex = 0x0200 | ac, .wValue = (AUDIO20_FU_CTRL_VOLUME << 8) | 1, .wLength = 2};
    assert(audiod_control_xfer_cb(0, CONTROL_STAGE_SETUP, &volume));
    tu_unaligned_write16(control, (uint16_t)(-20 * 256));
    assert(audiod_control_xfer_cb(0, CONTROL_STAGE_DATA, &volume));
    pcm[0] = 10000;
    assert(mp_usb_audio_write_stereo(mp_usb_audio_stream_id(), pcm, 1) == 1);
    assert(tu_fifo_read_n(fifo, pcm, 2) == 2 && pcm[0] >= 999 && pcm[0] <= 1000);
    select_alt(ac, 0);
    printf("%s %s: %u ISO packets, contiguous microphone samples; reopen, mute and volume OK\n",
           ac == 1 ? "HID+UAC2" : "HID+MSC+UAC2", speed == TUSB_SPEED_FULL ? "FS" : "HS", packets);
}

int main(void)
{
    run(configuration_fs, sizeof(configuration_fs), 1, TUSB_SPEED_FULL);
    run(configuration_hs, sizeof(configuration_hs), 1, TUSB_SPEED_HIGH);
    run(reader_fs, sizeof(reader_fs), 2, TUSB_SPEED_FULL);
    run(reader_hs, sizeof(reader_hs), 2, TUSB_SPEED_HIGH);
    return 0;
}
