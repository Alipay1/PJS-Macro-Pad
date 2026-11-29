#include "mp_board_io.h"
#include "mp_bus.h"
#include "esp_log.h"
#include "driver/ledc.h"
static uint32_t backlight_duty(uint8_t percent)
{
    return (uint32_t)percent * ((1u << LEDC_TIMER_10_BIT) - 1) / 100u;
}

void mp_backlight_apply(uint8_t percent)
{
    esp_err_t err = ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, backlight_duty(percent));
    if (err == ESP_OK) err = ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
    mp_bus_report(MP_BACKLIGHT, err, percent, 0);
}

void mp_backlight_init(uint8_t percent)
{
    const ledc_timer_config_t timer = {
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .duty_resolution = LEDC_TIMER_10_BIT,
        .timer_num = LEDC_TIMER_0,
        .freq_hz = 5000,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    esp_err_t err = ledc_timer_config(&timer);
    if (err == ESP_OK) {
        const ledc_channel_config_t channel = {
            .gpio_num = 24 /* DevKit v1.1 */,
            .speed_mode = LEDC_LOW_SPEED_MODE,
            .channel = LEDC_CHANNEL_0,
            .timer_sel = LEDC_TIMER_0,
            .duty = backlight_duty(percent),
            .hpoint = 0,
            .intr_type = LEDC_INTR_DISABLE,
        };
        err = ledc_channel_config(&channel);
    }
    if (err != ESP_OK) {
        ESP_LOGW("backlight", "backlight PWM unavailable (%s), keeping the GPIO on", esp_err_to_name(err));
        mp_bus_report(MP_BACKLIGHT, err, percent, 0);
        return;
    }
}

