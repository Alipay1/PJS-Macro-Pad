#include "mp_display.h"
#include "mp_wheel_trace.h"
#include "mp_layout.h"
#include "esp_timer.h"

#include <string.h>
#include <stdatomic.h>

#include "esp_async_memcpy.h"
#include "mp_panel.h"
#include "esp_lcd_mipi_dsi.h"
#include "esp_log.h"
#include "esp_cache.h"
#include "esp_lcd_panel_ops.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char *TAG = "mp_display";

extern const uint8_t boot_art[] asm("_binary_boot_art_bin_start");

static async_memcpy_handle_t s_copy;
static esp_lcd_panel_handle_t s_panel;
/* Front is read-only, back is ready to paint, spare is retiring. Wait only
 * before reusing the spare, after two refresh IRQs since it was superseded. */
static SemaphoreHandle_t s_front_lock;
static StaticSemaphore_t s_refresh_storage;
static SemaphoreHandle_t s_refresh;
static DRAM_ATTR uint32_t s_epoch;
static uint16_t *s_spare;
static bool s_spare_retired;
static uint32_t s_retire_at;
static pocket_rect s_previous_damage;
static uint16_t s_draw_rotation, s_front_rotation;
static bool s_has_frame, s_first_guest_frame;
static uint16_t *s_front, *s_back;
static atomic_bool s_loading;
static StaticSemaphore_t s_loading_done_storage, s_loading_wake_storage;
static SemaphoreHandle_t s_loading_done, s_loading_wake;

static bool IRAM_ATTR refresh_done(esp_lcd_panel_handle_t panel, esp_lcd_dpi_panel_event_data_t *event, void *ctx)
{
    BaseType_t wake = pdFALSE;
    __atomic_fetch_add(&s_epoch, 1, __ATOMIC_RELEASE);
    xSemaphoreGiveFromISR((SemaphoreHandle_t)ctx, &wake);
    return wake == pdTRUE;
}
static size_t s_budget;

static uint32_t gcd_u32(uint32_t a, uint32_t b)
{
    while (b != 0) {
        uint32_t t = a % b;
        a = b;
        b = t;
    }
    return a;
}

esp_err_t mp_display_start_boot(const mp_boot_view_t *first)
{
    esp_lcd_panel_handle_t panel;
    esp_err_t err = mp_panel_open(&panel);
    if (err != ESP_OK) return err;
    void *front = NULL, *back = NULL, *spare = NULL;
    err = esp_lcd_dpi_panel_get_frame_buffer(panel, 3, &front, &back, &spare);
    if (err != ESP_OK || !front || !back || !spare) {
        ESP_LOGE(TAG, "no DPI framebuffer: %s", esp_err_to_name(err));
        return err != ESP_OK ? err : ESP_ERR_INVALID_STATE;
    }
    s_panel = panel;
    s_front = front;  /* IDF starts scanout with fb[0]. */
    s_back = back;
    s_spare = spare;
    s_refresh = xSemaphoreCreateBinaryStatic(&s_refresh_storage);
    s_front_lock = xSemaphoreCreateMutex();
    if (!s_refresh || !s_front_lock) return ESP_ERR_NO_MEM;
    const esp_lcd_dpi_panel_event_callbacks_t callbacks = { .on_refresh_done = refresh_done };
    err = esp_lcd_dpi_panel_register_event_callbacks(s_panel, &callbacks, s_refresh);
    if (err != ESP_OK) return err;

    err = mp_display_show_boot(first);
    if (err != ESP_OK) return err;
    /* BSP initialization drives the brightness GPIO active. */
    return mp_panel_enable_light();
}

void mp_display_logical_size(uint16_t rotation, uint32_t *width, uint32_t *height)
{
    bool landscape = rotation == 90 || rotation == 270;
    if (width != NULL) {
        *width = landscape ? MP_PANEL_HEIGHT : MP_PANEL_WIDTH;
    }
    if (height != NULL) {
        *height = landscape ? MP_PANEL_WIDTH : MP_PANEL_HEIGHT;
    }
}

static void repair(pocket_display_esp_dpi *d, uint16_t *to, const uint16_t *from, pocket_rect r);

esp_err_t mp_display_create(uint16_t rotation, pocket_display_esp_dpi **out)
{
    if (out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    *out = NULL;
    if (s_back == NULL) return ESP_ERR_INVALID_STATE;
    if (!s_copy) {
        const async_memcpy_config_t copy_config = ASYNC_MEMCPY_DEFAULT_CONFIG();
        esp_err_t err = esp_async_memcpy_install_gdma_ahb(&copy_config, &s_copy);
        if (err != ESP_OK) return err;
    }
    uint32_t width = 0;
    uint32_t height = 0;
    mp_display_logical_size(rotation, &width, &height);

    /* Every strip starts and ends on a 128-byte cache line, and a turned
     * strip needs at least eight raster rows. */
    const uint32_t stride = width * 2;
    uint32_t row_alignment = 128 / gcd_u32(stride, 128);
    if (row_alignment == 0) {
        row_alignment = 1;
    }
    uint32_t strip_rows = row_alignment;
    while (strip_rows < 8) {
        strip_rows += row_alignment;
    }
    const size_t budget = (size_t)stride * strip_rows * 2;

    pocket_display_esp_dpi_config config = {
        .struct_size = sizeof(config),
        .framebuffer = s_back,
        .panel_width = MP_PANEL_WIDTH,
        .panel_height = MP_PANEL_HEIGHT,
        .role = POCKET_DISPLAY_ROLE_PRIMARY,
        .width = width,
        .height = height,
        .rotation = rotation,
        .scale = 1,
        .origin_x = 0,
        .origin_y = 0,
        .strip_rows = strip_rows,
        .row_alignment = row_alignment,
        .frame_buffer_budget = budget,
        .copy = s_copy,
        .move_copy = NULL,
    };
    s_draw_rotation = rotation;
    s_budget = budget;
    *out = pocket_display_esp_dpi_create(&config);
    if (*out == NULL) {
        return ESP_ERR_NO_MEM;
    }
    /* The boot painter swaps complete frames. Seed the guest's retained back buffer. */
    if (s_has_frame && !atomic_load(&s_loading)) repair(*out, s_back, s_front, s_previous_damage);
    s_first_guest_frame = true;
    ESP_LOGI(TAG, "picture %" PRIu32 "x%" PRIu32 " at %u degrees on a %dx%d panel, strip %"
                  PRIu32 " rows, %u bytes of staging",
             width, height, (unsigned)rotation, MP_PANEL_WIDTH, MP_PANEL_HEIGHT, strip_rows,
             (unsigned)budget);
    return ESP_OK;
}

static pocket_rect rect_union(pocket_rect a, pocket_rect b)
{
    if (!a.width) return b;
    if (!b.width) return a;
    uint32_t x = a.x < b.x ? a.x : b.x, y = a.y < b.y ? a.y : b.y;
    uint32_t end_x = (a.x+a.width > b.x+b.width) ? a.x+a.width : b.x+b.width;
    uint32_t end_y = (a.y+a.height > b.y+b.height) ? a.y+a.height : b.y+b.height;
    return (pocket_rect){.struct_size = sizeof(a), .x=x, .y=y, .width=end_x-x, .height=end_y-y};
}

static void repair(pocket_display_esp_dpi *d, uint16_t *to, const uint16_t *from, pocket_rect r)
{
    int64_t start = mp_wheel_sample_now ? esp_timer_get_time() : 0;
    esp_err_t err = pocket_display_esp_dpi_copy_damage(d, to, from, &r);
    if (err != ESP_OK) {
        /* A failed accelerator submission must not become a stale tile two frames later. */
        uint32_t y = r.y & ~1u, end = (r.y + r.height + 1u) & ~1u;
        size_t offset = y * MP_PANEL_WIDTH, bytes = (end-y) * MP_PANEL_WIDTH * sizeof(*to);
        ESP_ERROR_CHECK(esp_cache_msync((void *)(from+offset),bytes,ESP_CACHE_MSYNC_FLAG_DIR_M2C));
        memcpy(to+offset,from+offset,bytes);
        ESP_ERROR_CHECK(esp_cache_msync(to+offset,bytes,ESP_CACHE_MSYNC_FLAG_DIR_C2M));
        r.width = MP_PANEL_WIDTH; r.height = end-y;
    }
    if (mp_wheel_sample_now) {
        mp_wheel_sample_now->mirror += esp_timer_get_time() - start;
        mp_wheel_sample_now->bytes += r.width * r.height * sizeof(*to);
    }
}

static void wait_for_spare(void)
{
    while (s_spare_retired && (int32_t)(__atomic_load_n(&s_epoch, __ATOMIC_ACQUIRE) - s_retire_at) < 0)
        xSemaphoreTake(s_refresh, portMAX_DELAY);
}

static esp_err_t swap_frame(uint32_t y, uint32_t height, uint16_t rotation)
{
    int64_t start = mp_wheel_sample_now ? esp_timer_get_time() : 0;
    wait_for_spare();
    /* IDF selects its internal framebuffer by pointer. Passing its base is
     * zero-copy; y bounds only limit IDF's cache writeback. */
    esp_err_t err = esp_lcd_panel_draw_bitmap(s_panel, 0, y, MP_PANEL_WIDTH, y + height, s_back);
    if (err != ESP_OK) return err;
    s_retire_at = __atomic_load_n(&s_epoch, __ATOMIC_ACQUIRE) + 2;
    s_spare_retired = true;
    if (mp_wheel_sample_now) {
        int64_t now = esp_timer_get_time();
        mp_wheel_sample_now->fence = now - start;
        mp_wheel_sample_now->present_at = (uint32_t)now;
        mp_wheel_sample_now->painted = true;
    }
    xSemaphoreTake(s_front_lock, portMAX_DELAY);
    uint16_t *retired = s_front;
    s_front = s_back; s_back = s_spare; s_spare = retired;
    s_front_rotation = rotation; s_has_frame = true;
    xSemaphoreGive(s_front_lock);
    return ESP_OK;
}

esp_err_t mp_display_show_boot(const mp_boot_view_t *view)
{
    mp_boot_paint(s_back, boot_art, view);
    esp_err_t err = swap_frame(0, MP_PANEL_HEIGHT, view->rotation);
    if (err != ESP_OK) return err;
    s_previous_damage = (pocket_rect){.struct_size = sizeof(pocket_rect), .width = MP_PANEL_WIDTH, .height = MP_PANEL_HEIGHT};
    return ESP_OK;
}

/* Keep s_back exclusively for the guest (even during its first, slow frame).
 * The loader renders only to a retired spare and exchanges front/spare. */
static esp_err_t present_loading(const mp_boot_view_t *view)
{
    wait_for_spare();
    mp_boot_paint(s_spare, boot_art, view);
    esp_err_t err = esp_lcd_panel_draw_bitmap(s_panel, 0, 0, MP_PANEL_WIDTH, MP_PANEL_HEIGHT, s_spare);
    if (err != ESP_OK) return err;
    s_retire_at = __atomic_load_n(&s_epoch, __ATOMIC_ACQUIRE) + 2;
    s_spare_retired = true;
    xSemaphoreTake(s_front_lock, portMAX_DELAY);
    uint16_t *retired = s_front;
    s_front = s_spare; s_spare = retired;
    s_front_rotation = view->rotation;
    xSemaphoreGive(s_front_lock);
    return ESP_OK;
}

static void loading_task(void *arg)
{
    mp_boot_view_t view = {.stage=MP_BOOT_RELOADING, .rotation=(uint16_t)(uintptr_t)arg};
    while (atomic_load(&s_loading)) {
        if (xSemaphoreTake(s_loading_wake, pdMS_TO_TICKS(100)) == pdTRUE || !atomic_load(&s_loading)) break;
        ++view.phase;
        esp_err_t err = present_loading(&view);
        if (err != ESP_OK) { ESP_LOGW(TAG, "loading frame: %s", esp_err_to_name(err)); break; }
    }
    ESP_LOGI(TAG, "reload splash: %u animated frames", view.phase);
    xSemaphoreGive(s_loading_done);
    vTaskDelete(NULL);
}

esp_err_t mp_display_loading_begin(uint16_t rotation)
{
    if (!s_panel || atomic_load(&s_loading)) return ESP_ERR_INVALID_STATE;
    if (!s_loading_done) {
        s_loading_done = xSemaphoreCreateBinaryStatic(&s_loading_done_storage);
        s_loading_wake = xSemaphoreCreateBinaryStatic(&s_loading_wake_storage);
    }
    xSemaphoreTake(s_loading_wake, 0); /* discard a stop sent after a failed present */
    mp_boot_view_t view = {.stage=MP_BOOT_RELOADING, .rotation=rotation};
    esp_err_t err = present_loading(&view);
    if (err != ESP_OK) return err;
    s_previous_damage = (pocket_rect){.struct_size=sizeof(pocket_rect), .width=MP_PANEL_WIDTH, .height=MP_PANEL_HEIGHT};
    s_first_guest_frame = true;
    atomic_store(&s_loading, true);
    if (xTaskCreate(loading_task, "reload_screen", 3072, (void *)(uintptr_t)rotation, 4, NULL) != pdPASS) {
        atomic_store(&s_loading, false);
        return ESP_ERR_NO_MEM; /* first full-screen frame remains on scanout */
    }
    ESP_LOGI(TAG, "reload splash submitted");
    return ESP_OK;
}

void mp_display_loading_end(void)
{
    if (atomic_exchange(&s_loading, false)) {
        xSemaphoreGive(s_loading_wake);
        xSemaphoreTake(s_loading_done, portMAX_DELAY);
    }
}

esp_err_t mp_display_show_reload_error(uint16_t rotation)
{
    mp_display_loading_end();
    const mp_boot_view_t error = {.rotation=rotation, .stage=MP_BOOT_ERROR};
    return present_loading(&error); /* never reassign the guest's retained s_back */
}

void mp_display_end_frame(pocket_display_esp_dpi *d, int32_t status)
{
    pocket_rect changed;
    bool painted = pocket_display_esp_dpi_take_damage(d, &changed);
    if (atomic_load(&s_loading) && (painted || status != POCKET_STATUS_OK)) {
        mp_display_loading_end(); /* no native present may race this guest present */
        if (status != POCKET_STATUS_OK) {
            ESP_ERROR_CHECK_WITHOUT_ABORT(mp_display_show_reload_error(s_draw_rotation));
            pocket_display_esp_dpi_invalidate(d);
            return;
        }
    }
    if (!painted) return;
    if (status != POCKET_STATUS_OK || swap_frame(changed.y, changed.height, s_draw_rotation) != ESP_OK) {
        repair(d, s_back, s_front, changed);
        pocket_display_esp_dpi_invalidate(d);
        return;
    }
    if (s_first_guest_frame) {
        s_first_guest_frame = false;
        ESP_LOGI(TAG, "first keyboard frame submitted");
    }
    /* The free buffer last held frame N-2. Copy damage N-1 AND N before
     * retained drawing resumes. Don't turn two distant rectangles into an
     * unnecessary whole-panel blit. */
    pocket_rect both = rect_union(s_previous_damage, changed);
    if (both.width*both.height <= s_previous_damage.width*s_previous_damage.height + changed.width*changed.height) {
        repair(d, s_back, s_front, both);
    } else {
        repair(d, s_back, s_front, s_previous_damage);
        repair(d, s_back, s_front, changed);
    }
    s_previous_damage = changed;
    pocket_display_esp_dpi_set_back_buffer(d, s_back);
}

esp_err_t mp_display_snapshot(uint16_t *pixels, size_t bytes, uint16_t *rotation)
{
    const size_t required = MP_PANEL_WIDTH * MP_PANEL_HEIGHT * sizeof(*pixels);
    if (!pixels || bytes < required || !rotation) return ESP_ERR_INVALID_ARG;
    xSemaphoreTake(s_front_lock, portMAX_DELAY);
    esp_err_t err = ESP_ERR_INVALID_STATE;
    if (s_has_frame) {
        err = esp_cache_msync(s_front, required, ESP_CACHE_MSYNC_FLAG_DIR_M2C);
        if (err == ESP_OK) {
            memcpy(pixels, s_front, required);
            *rotation = s_front_rotation;
        }
    }
    xSemaphoreGive(s_front_lock);
    return err;
}

size_t mp_display_frame_buffer_bytes(void)
{
    return s_budget;
}
