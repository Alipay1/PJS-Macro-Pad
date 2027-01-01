#include "mp_codec.h"
#include "esp_board_manager_includes.h"
#include "esp_codec_dev.h"
static dev_audio_codec_handles_t *handles[2];
static const char *name(bool in) { return in ? ESP_BOARD_DEVICE_NAME_AUDIO_ADC : ESP_BOARD_DEVICE_NAME_AUDIO_DAC; }
esp_err_t mp_codec_open(bool in, unsigned rate)
{
    if (handles[in]) return ESP_ERR_INVALID_STATE;
    esp_err_t err = esp_board_device_init(name(in));
    if (err != ESP_OK) return err;
    dev_audio_codec_handles_t *dev = NULL;
    err = esp_board_device_get_handle(name(in), (void **)&dev);
    if (err == ESP_OK && (!dev || !dev->codec_dev)) err = ESP_ERR_INVALID_STATE;
    if (err == ESP_OK) {
        esp_codec_dev_sample_info_t format = {.bits_per_sample=16, .channel=2, .channel_mask=3, .sample_rate=rate};
        if (esp_codec_dev_open(dev->codec_dev,&format) != ESP_CODEC_DEV_OK) err = ESP_FAIL;
        else if ((in ? esp_codec_dev_set_in_gain(dev->codec_dev,24.0f) : esp_codec_dev_set_out_vol(dev->codec_dev,45)) != ESP_CODEC_DEV_OK) {
            esp_codec_dev_close(dev->codec_dev); err = ESP_FAIL;
        } else handles[in] = dev;
    }
    if (err != ESP_OK) esp_board_device_deinit(name(in));
    return err;
}
void mp_codec_close(bool in)
{
    if (handles[in]) { esp_codec_dev_close(handles[in]->codec_dev); handles[in]=NULL; esp_board_device_deinit(name(in)); }
}
esp_err_t mp_codec_enable_input(bool enabled)
{
    const audio_codec_data_if_t *rx = handles[true] ? handles[true]->data_if : NULL;
    if (!rx || !rx->enable) return ESP_ERR_INVALID_STATE;
    return rx->enable(rx, ESP_CODEC_DEV_TYPE_IN, enabled) == ESP_CODEC_DEV_OK ? ESP_OK : ESP_FAIL;
}
esp_err_t mp_codec_read(void *dst, size_t len)
{
    return handles[true] && esp_codec_dev_read(handles[true]->codec_dev,dst,len)==ESP_CODEC_DEV_OK ? ESP_OK : ESP_FAIL;
}
esp_err_t mp_codec_write(void *src, size_t len)
{
    return handles[false] && esp_codec_dev_write(handles[false]->codec_dev,src,len)==ESP_CODEC_DEV_OK ? ESP_OK : ESP_FAIL;
}
