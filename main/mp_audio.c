#include "mp_audio.h"
#include "mp_bus.h"

#include <math.h>
#include <stdint.h>

#include "mp_codec.h"
#include <stdlib.h>
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "freertos/idf_additions.h"
#include "esp_heap_caps.h"
#include "mp_usb_audio.h"

#define MP_AUDIO_SAMPLE_RATE MP_USB_AUDIO_SAMPLE_RATE
#define MP_AUDIO_CHANNELS 2
#define MP_AUDIO_CLICK_FRAMES (MP_AUDIO_SAMPLE_RATE * 45 / 1000)
#define MP_AUDIO_QUEUE_DEPTH 4

static const char *TAG = "mp_audio";
static bool mic_ready;
static QueueHandle_t s_clicks;
/* Codec copies PCM into its I2S DMA buffers. Keep this waveform and audio
 * worker stacks out of internal SRAM needed by concurrent SD and SDIO DMA. */
#define CLICK_BYTES (MP_AUDIO_CLICK_FRAMES * MP_AUDIO_CHANNELS * sizeof(int16_t))
static int16_t *s_click_pcm;
static int16_t s_mic_pcm[MP_USB_AUDIO_BLOCK_FRAMES * MP_AUDIO_CHANNELS];

static void render_click(void)
{
    for (size_t i = 0; i < MP_AUDIO_CLICK_FRAMES; ++i) {
        float phase = 2.0f * (float)M_PI * (float)i / MP_AUDIO_SAMPLE_RATE;
        float envelope = 1.0f - (float)i / (MP_AUDIO_CLICK_FRAMES - 1);
        envelope *= envelope;
        if (i < 32) {
            envelope *= (float)i / 32.0f;
        }
        float sample = (sinf(phase * 880.0f) + 0.45f * sinf(phase * 1320.0f)) * envelope;
        int16_t value = (int16_t)(sample * 6200.0f);
        s_click_pcm[i * 2] = value;
        s_click_pcm[i * 2 + 1] = value;
    }
}

#ifdef MP_BOARD_HIL
static uint32_t mic_ticket;
esp_err_t mp_audio_test_mic(uint32_t ticket)
{
    uint32_t idle = 0;
    return mic_ready && __atomic_compare_exchange_n(&mic_ticket, &idle, ticket, false, __ATOMIC_RELEASE, __ATOMIC_RELAXED)
        ? ESP_OK : ESP_ERR_INVALID_STATE;
}
#endif
static void microphone_task(void *arg)
{
    (void)arg;
    bool rx_on = true; /* esp_codec_dev_open starts the input channel. */
    unsigned capture_id = 0;
    while (true) {
        uint32_t ticket = 0;
#ifdef MP_BOARD_HIL
        ticket = __atomic_exchange_n(&mic_ticket, 0, __ATOMIC_ACQUIRE);
#endif
        const unsigned stream = mp_usb_audio_stream_id();
        esp_err_t ret = ESP_OK;
        /* Restart RX even if the host closed and reopened during a read.
         * Enabling RX clears queued DMA data without restarting the DAC. */
        if (rx_on && (!stream || stream != capture_id)) {
            ret = mp_codec_enable_input(false);
            if (ret == ESP_OK) rx_on = false;
        }
        if (!ticket && !stream && ret == ESP_OK) {
            vTaskDelay(pdMS_TO_TICKS(5));
            continue;
        }
        if (!rx_on) {
            ret = mp_codec_enable_input(true);
            rx_on = ret == ESP_OK;
            capture_id = stream;
        }
        if (ret == ESP_OK) ret = mp_codec_read(s_mic_pcm, sizeof(s_mic_pcm));
        if (ticket) {
            int peak = 0;
            for (unsigned i = 0; ret == ESP_OK && i < MP_USB_AUDIO_BLOCK_FRAMES; ++i) {
                int mag = abs(s_mic_pcm[i * MP_AUDIO_CHANNELS]);
                if (mag > peak) peak = mag;
            }
            mp_bus_send(MP_MIC, (mp_board_event_t){ret, ret == ESP_OK ? MP_USB_AUDIO_BLOCK_FRAMES : 0, peak, ticket});
        }
        if (ret != ESP_OK) {
            ESP_LOGW(TAG, "microphone read failed: 0x%x", ret);
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        mp_usb_audio_write_stereo(stream, s_mic_pcm, MP_USB_AUDIO_BLOCK_FRAMES);
    }
}

static esp_err_t microphone_init(void)
{
    if (mic_ready) return ESP_OK;
    esp_err_t err = mp_codec_open(true, MP_AUDIO_SAMPLE_RATE);
    if (err != ESP_OK) return err;
    if (xTaskCreatePinnedToCoreWithCaps(microphone_task, "mp_microphone", 4096, NULL, 5, NULL, 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        mp_codec_close(true);
        return ESP_ERR_NO_MEM;
    }
    mic_ready = true;
    ESP_LOGI(TAG, "ES8311 microphone ready, %u Hz", MP_AUDIO_SAMPLE_RATE);
    return ESP_OK;
}

static void audio_task(void *arg)
{
    (void)arg;
    uint32_t token;
    while (xQueueReceive(s_clicks, &token, portMAX_DELAY) == pdTRUE) {
        int ret = mp_codec_write(s_click_pcm, CLICK_BYTES);
        mp_bus_send(MP_SPEAKER, (mp_board_event_t){ret == ESP_OK ? ESP_OK : ESP_FAIL, MP_AUDIO_CLICK_FRAMES, 0, token});
        if (ret != ESP_OK) {
            ESP_LOGW(TAG, "key sound write failed: 0x%x", ret);
        }
    }
}

static esp_err_t speaker_init(void)
{
    if (s_clicks != NULL) {
        return ESP_OK;
    }
    esp_err_t err = mp_codec_open(false, MP_AUDIO_SAMPLE_RATE);
    if (err != ESP_OK) return err;
    s_clicks = xQueueCreate(MP_AUDIO_QUEUE_DEPTH, sizeof(uint32_t));
    if (s_clicks == NULL) {
        mp_codec_close(false);
        return ESP_ERR_NO_MEM;
    }
    s_click_pcm = heap_caps_malloc(CLICK_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (s_click_pcm) render_click();
    if (!s_click_pcm || xTaskCreateWithCaps(audio_task, "mp_audio", 4096, NULL, 4, NULL,
            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        free(s_click_pcm); s_click_pcm = NULL;
        vQueueDelete(s_clicks);
        s_clicks = NULL;
        mp_codec_close(false);
        return ESP_ERR_NO_MEM;
    }
    ESP_LOGI(TAG, "ES8311 speaker ready, %u Hz", MP_AUDIO_SAMPLE_RATE);
    return ESP_OK;
}

void mp_audio_init(void)
{
    esp_err_t speaker_err = speaker_init();
    mp_bus_report(MP_SPEAKER, speaker_err, 0, 0);
    if (speaker_err != ESP_OK) {
        ESP_LOGW(TAG, "speaker unavailable: %s", esp_err_to_name(speaker_err));
    }
    /* A missing click buffer/task must not disable USB capture. */
    esp_err_t mic_err = microphone_init();
    mp_bus_report(MP_MIC, mic_err, 0, 0);
    if (mic_err != ESP_OK) {
        ESP_LOGW(TAG, "USB microphone unavailable: %s", esp_err_to_name(mic_err));
    }
}

void mp_audio_play_key(void)
{
    if (s_clicks == NULL) {
        return;
    }
    uint32_t token = 0;
    if (xQueueSend(s_clicks, &token, 0) != pdTRUE) {
        ESP_LOGD(TAG, "key sound queue full");
    }
}

#ifdef MP_BOARD_HIL
esp_err_t mp_audio_test_click(uint32_t ticket)
{
    return s_clicks && xQueueSend(s_clicks, &ticket, 0) == pdTRUE ? ESP_OK : ESP_ERR_INVALID_STATE;
}
#endif
