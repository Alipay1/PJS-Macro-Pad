#include "mp_touch.h"
#include "mp_touch_validate.h"
#include "mp_st7123_report.h"
#include "mp_bus.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_board_manager_includes.h"
#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <inttypes.h>
#include <string.h>

static const char *TAG = "mp_input";
static i2c_master_bus_handle_t bus;
static i2c_master_dev_handle_t dev;
static gpio_num_t scl, sda;
static uint16_t width, height;
static unsigned slots;
static uint32_t polls, io_errors, bad_reports, downs, ups;
#define COUNT(n) __atomic_fetch_add(&(n), 1, __ATOMIC_RELAXED)
#define LOAD(n) __atomic_load_n(&(n), __ATOMIC_RELAXED)

static esp_err_t reg_read(uint16_t reg, void *data, size_t size)
{
    const uint8_t addr[2] = {reg >> 8, reg & 0xff};
    return i2c_master_transmit_receive(dev, addr, sizeof(addr), data, size, 40);
}

static void sample_task(void *arg)
{
    mp_board_event_t last = {.value = -2};
    bool wait_lift = false;
    unsigned consecutive = 0;
    for (;;) {
        uint8_t flags = 0, report[MP_ST_SLOTS * MP_ST_REPORT_BYTES];
        uint16_t x = 0, y = 0;
        bool down = false;
        esp_err_t io = reg_read(0x0010, &flags, 1);
        esp_err_t decoded = ESP_OK;
        if (io == ESP_OK && (flags & 0x08)) {
            io = reg_read(0x0014, report, MP_ST_REPORT_BYTES * slots);
            if (io == ESP_OK) decoded = mp_st_first_contact(report, MP_ST_REPORT_BYTES * slots,
                                                           width, height, &down, &x, &y);
        }
        COUNT(polls);
        if (io != ESP_OK) COUNT(io_errors);
        if (decoded != ESP_OK) COUNT(bad_reports);
        esp_err_t err = mp_touch_validate(io != ESP_OK ? io : decoded, down, x, y, width, height, &wait_lift);
        if (io != ESP_OK || decoded != ESP_OK) {
            if (++consecutive == 1) ESP_LOGW(TAG, "touch sample rejected: io=%s data=%s SCL=%d SDA=%d",
                    esp_err_to_name(io), esp_err_to_name(decoded), gpio_get_level(scl), gpio_get_level(sda));
            /* Recover the dedicated master only on a timeout/stuck line. An
             * idle NACK is not a reason to reset the TDDI or power-cycle LCD. */
            if ((consecutive == 3 || consecutive % 25 == 0) && io != ESP_OK &&
                (io == ESP_ERR_TIMEOUT || !gpio_get_level(scl) || !gpio_get_level(sda))) {
                ESP_LOGW(TAG, "touch I2C recovery: %s", esp_err_to_name(i2c_master_bus_reset(bus)));
            }
        } else if (consecutive) {
            ESP_LOGI(TAG, "touch transfers resumed after %u rejected samples", consecutive); consecutive = 0;
        }
        down = down && err == ESP_OK;
        mp_board_event_t next = {.error=err, .value=down ? x : -1, .detail=down ? y : -1};
        if (next.error != last.error || next.value != last.value || next.detail != last.detail) {
            while (mp_bus_send(MP_TOUCH, next) != ESP_OK) vTaskDelay(1);
            if (down && last.value < 0) COUNT(downs);
            if (!down && last.value >= 0) COUNT(ups);
            last = next;
        }
        vTaskDelay(pdMS_TO_TICKS(consecutive ? 40 : 10));
    }
}

/* DevKit v1.1: connector pin 23 is TP_RST (GPIO47); the adjacent RC is on
 * LCD_RST, not TP_RST. Pulse before the LCD sequence, never on a live panel. */
esp_err_t mp_touch_reset(void)
{
    const gpio_num_t rst = GPIO_NUM_47;
    const gpio_config_t io = { .pin_bit_mask = 1ULL << rst, .mode = GPIO_MODE_INPUT_OUTPUT };
    ESP_RETURN_ON_ERROR(gpio_set_level(rst, 1), TAG, "preload TP_RST");
    ESP_RETURN_ON_ERROR(gpio_config(&io), TAG, "configure TP_RST");
    vTaskDelay(pdMS_TO_TICKS(12));
    ESP_RETURN_ON_ERROR(gpio_set_level(rst, 0), TAG, "assert TP_RST");
    vTaskDelay(pdMS_TO_TICKS(12));
    int low = gpio_get_level(rst);
    ESP_RETURN_ON_ERROR(gpio_set_level(rst, 1), TAG, "release TP_RST");
    vTaskDelay(pdMS_TO_TICKS(25));
    int high = gpio_get_level(rst);
    ESP_LOGI(TAG, "TP_RST GPIO%d pad asserted=%d released=%d (expected 0/1)", (int)rst, low, high);
    return !low && high ? ESP_OK : ESP_ERR_INVALID_RESPONSE;
}

/* The UI no longer waits for I2C. Use the board's rated clock rather than a
 * 400 kHz idle-only probe. Board Manager owns the bus/pins; this task is the
 * sole device owner and gives every transaction a deadline. */
esp_err_t mp_touch_start(void)
{
    if (dev) return ESP_ERR_INVALID_STATE;
    dev_lcd_touch_config_t *cfg = NULL;
    ESP_RETURN_ON_ERROR(esp_board_device_get_config(ESP_BOARD_DEVICE_NAME_LCD_TOUCH, (void **)&cfg), TAG, "touch config");
    if (!cfg || !cfg->chip || strcmp(cfg->chip,"st7123") || !cfg->sub_type || strcmp(cfg->sub_type,"i2c") ||
        cfg->sub_cfg.i2c.i2c_addr_count != 1 || cfg->touch_config.flags.swap_xy ||
        cfg->touch_config.flags.mirror_x || cfg->touch_config.flags.mirror_y || cfg->touch_config.process_coordinates)
        return ESP_ERR_NOT_SUPPORTED;
    const char *name = cfg->sub_cfg.i2c.i2c_name;
    i2c_master_bus_config_t *pins = NULL;
    ESP_RETURN_ON_ERROR(esp_board_periph_get_config(name, (void **)&pins), TAG, "touch pins");
    scl=pins->scl_io_num; sda=pins->sda_io_num;
    ESP_RETURN_ON_ERROR(esp_board_periph_ref_handle(name, (void **)&bus), TAG, "touch bus");
    const i2c_device_config_t device = {.dev_addr_length=I2C_ADDR_BIT_LEN_7,
        .device_address=cfg->sub_cfg.i2c.i2c_addr[0] >> 1,
        .scl_speed_hz=cfg->sub_cfg.i2c.io_i2c_config.scl_speed_hz};
    esp_err_t err = i2c_master_probe(bus,device.device_address,40);
    if (err == ESP_ERR_TIMEOUT && i2c_master_bus_reset(bus)==ESP_OK) err=i2c_master_probe(bus,device.device_address,40);
    if (err != ESP_OK) { ESP_LOGW(TAG,"touch probe 0x%02x: %s, SCL=%d SDA=%d", (unsigned)device.device_address,
        esp_err_to_name(err), gpio_get_level(scl),gpio_get_level(sda)); goto fail; }
    if ((err=i2c_master_bus_add_device(bus,&device,&dev)) != ESP_OK) goto fail;
    uint8_t limits[5], again[5], fw, rev[4];
    width=cfg->touch_config.x_max; height=cfg->touch_config.y_max;
    if ((err=reg_read(0x0005,limits,sizeof(limits))) != ESP_OK || (err=reg_read(0x0005,again,sizeof(again))) != ESP_OK ||
        (err=reg_read(0x0000,&fw,1)) != ESP_OK || (err=reg_read(0x000c,rev,sizeof(rev))) != ESP_OK) goto fail;
    if (memcmp(limits,again,sizeof(limits)) || !mp_st_descriptor(limits,width,height)) { err=ESP_ERR_INVALID_RESPONSE; goto fail; }
    slots=limits[4];
    ESP_LOGI("ST7123", "Firmware version: %u(%u.%u.%u.%u), Max.X: %u, Max.Y: %u, Max.Touchs: %u",
             fw,rev[0],rev[1],rev[2],rev[3],width,height,slots);
    ESP_LOGI(TAG,"touch bus at %"PRIu32" Hz, bounded %u-slot reports",device.scl_speed_hz,slots);
    if (xTaskCreate(sample_task,"board_touch",4096,NULL,4,NULL)==pdPASS) return ESP_OK;
    err=ESP_ERR_NO_MEM;
fail:
    if (dev) { i2c_master_bus_rm_device(dev); dev=NULL; }
    esp_board_periph_unref_handle(name); bus=NULL;
    return err;
}
uint32_t mp_touch_errors(void) { return LOAD(io_errors) + LOAD(bad_reports); }
#ifdef MP_BOARD_HIL
void mp_touch_stats(uint32_t *samples, uint32_t *errors, uint32_t *invalid, uint32_t *presses, uint32_t *lifts)
{
    *samples=LOAD(polls); *errors=LOAD(io_errors); *invalid=LOAD(bad_reports); *presses=LOAD(downs); *lifts=LOAD(ups);
}
#endif
