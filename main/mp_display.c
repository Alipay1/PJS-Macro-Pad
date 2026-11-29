#include "mp_display.h"
#include "mp_wheel_trace.h"
#include "mp_drawer_paint.h"
#include "esp_heap_caps.h"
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

/* Guest receives all input as before, but is NOT the compositor for the drawer.
 * Immutable sheet sprites and the dimmed keyboard are scanout-oriented; the PPA
 * copies them onto a retired spare. Never move pixels on the scanned surface or
 * feed composed pixels back into the guest retained framebuffer. */
#define DRAWER_LAYER_BYTES ((size_t)MP_PANEL_WIDTH * MP_PANEL_HEIGHT * sizeof(uint16_t))
#define DRAWER_TRAVEL_US 185000
static struct {
    const mp_config *cfg;
    mp_drawer_layout_t g;
    int rot, page, sheet, pressed, cached_page[2], cached_sheet[2], cached_head[2], cached_pressed[2],
        cache_slot;
    uint16_t *shade, *layer[2];
    bool active, want, shade_dirty, shade_valid, repaint;
    int shade_head;
    int from, visible;
    int64_t began;
} drawer;
static void free_layers(void)
{
    heap_caps_free(drawer.shade);
    heap_caps_free(drawer.layer[0]);
    heap_caps_free(drawer.layer[1]);
    memset(&drawer, 0, sizeof(drawer));
}
void mp_display_drawer_reset(void)
{
    /* No guest callbacks may race teardown (mp_ui_stop joins the runner). */
    free_layers();
    mp_drawer_assets_release();
}
static uint16_t *new_layer(void)
{
    return heap_caps_aligned_alloc(64, DRAWER_LAYER_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}
bool mp_display_drawer_target(bool open, const mp_config *cfg, int page, int rot)
{
    if (!open && !drawer.active)
        return true;
    if (open && !drawer.active) {
        const mp_page_t *pg = mp_config_page(cfg, page);
        const mp_navigation_t *nav = mp_config_navigation(cfg);
        mp_rect_t grid;
        if (!pg || !nav || rot != s_draw_rotation || !mp_layout_grid(rot, pg->rows, pg->cols, &grid))
            return false;
        if (!drawer.shade) {
            drawer.shade = new_layer();
            drawer.layer[0] = new_layer();
            if (!drawer.shade || !drawer.layer[0]) {
                free_layers();
                return false;
            }
            drawer.layer[1] = new_layer(); /* optional second MRU sheet */
            drawer.cached_sheet[0] = drawer.cached_sheet[1] = -1;
        }
        drawer.g = mp_drawer_geometry(rot, grid.y, nav);
        drawer.cfg = cfg;
        drawer.rot = rot;
        drawer.page = page;
        int index = 0;
        while (index < nav->count && (nav->targets ? nav->targets[index] : index) != page)
            index++;
        drawer.sheet = (index == nav->count ? 0 : index) / drawer.g.capacity;
        drawer.pressed = -1;
        drawer.active = true;
        drawer.visible = 0;
        drawer.shade_dirty = !drawer.shade_valid || drawer.shade_head != grid.y;
        drawer.repaint = true;
    }
    drawer.want = open;
    drawer.from = drawer.visible;
    drawer.began = esp_timer_get_time();
    if (!open && drawer.pressed != -1) {
        drawer.pressed = -1;
        drawer.repaint = true;
    }
    return true;
}
void mp_display_drawer_sheet(int sheet)
{
    if (drawer.active && drawer.want && sheet >= 0 && sheet < drawer.g.pages && sheet != drawer.sheet) {
        drawer.sheet = sheet;
        drawer.pressed = -1;
        drawer.repaint = true;
    }
}
void mp_display_drawer_press(int ordinal)
{
    if (drawer.active && drawer.want && drawer.pressed != ordinal) {
        drawer.pressed = ordinal;
        drawer.repaint = true;
    }
}
bool mp_display_drawer_settled(void)
{
    return !drawer.active || (drawer.want && drawer.visible == drawer.g.body);
}
/* Convert whole logical horizontal bands into contiguous panel rectangles. */
static mp_rect_t band(int rot, int y, int h)
{
    if (rot == 90)
        return (mp_rect_t){y, 0, h, MP_PANEL_HEIGHT};
    if (rot == 270)
        return (mp_rect_t){MP_PANEL_WIDTH - y - h, 0, h, MP_PANEL_HEIGHT};
    if (rot == 180)
        return (mp_rect_t){0, MP_PANEL_HEIGHT - y - h, MP_PANEL_WIDTH, h};
    return (mp_rect_t){0, y, MP_PANEL_WIDTH, h};
}
/* One-time dimming per open, not a full-screen alpha blend per animation tick. */
static void bake_shade(void)
{
    esp_cache_msync(s_back, DRAWER_LAYER_BYTES, ESP_CACHE_MSYNC_FLAG_DIR_M2C);
    uint16_t red[32], green[64], blue[32];
    for (unsigned i = 0; i < 32; i++) {
        red[i] = (uint16_t)(((i * 42 + 2 * 58 + 50) / 100) << 11);
        blue[i] = (i * 42 + 3 * 58 + 50) / 100;
    }
    for (unsigned i = 0; i < 64; i++)
        green[i] = (uint16_t)(((i * 42 + 6 * 58 + 50) / 100) << 5);
    memcpy(drawer.shade, s_back, DRAWER_LAYER_BYTES);
    mp_rect_t r = band(drawer.rot, drawer.g.head, drawer.g.h - drawer.g.head);
    for (int y = r.y; y < r.y + r.h; y++) {
        uint16_t *dst = drawer.shade + y * MP_PANEL_WIDTH + r.x;
        const uint16_t *src = s_back + y * MP_PANEL_WIDTH + r.x;
        for (int x = 0; x < r.w; x++) {
            uint16_t c = src[x];
            dst[x] = red[c >> 11] | green[(c >> 5) & 63] | blue[c & 31];
        }
    }
    /* Replace the guest's closed chevron in the frozen copy, not its retained tree. */
    int cx = drawer.g.w - 25, cy = (drawer.g.head - 2) / 2, src_u, src_v;
    mp_layout_to_panel(drawer.rot, drawer.g.w - 2, cy, &src_u, &src_v);
    uint16_t bg = s_back[src_v * MP_PANEL_WIDTH + src_u],
             accent = mp_drawer_accent(drawer.cfg, drawer.page);
    for (int y = cy - 10; y <= cy + 10; y++)
        for (int x = cx - 12; x <= cx + 12; x++) {
            int u, v;
            mp_layout_to_panel(drawer.rot, x, y, &u, &v);
            drawer.shade[v * MP_PANEL_WIDTH + u] =
                (y >= cy && y < cy + 2 && x >= cx - 5 && x <= cx + 5) ? accent : bg;
        }
    drawer.shade_head = drawer.g.head;
    drawer.shade_valid = true;
    esp_cache_msync(drawer.shade, DRAWER_LAYER_BYTES, ESP_CACHE_MSYNC_FLAG_DIR_C2M);
}
static uint16_t *sheet_layer(void)
{
    for (int i = 0; i < 2; i++)
        if (drawer.layer[i] && drawer.cached_sheet[i] == drawer.sheet &&
            drawer.cached_page[i] == drawer.page && drawer.cached_head[i] == drawer.g.head &&
            drawer.cached_pressed[i] == drawer.pressed) {
            drawer.cache_slot = i;
            return drawer.layer[i];
        }
    int i = drawer.layer[1] ? 1 - drawer.cache_slot : 0;
    uint16_t *out = drawer.layer[i];
    mp_drawer_paint(out, drawer.rot, drawer.g, drawer.cfg, drawer.sheet, drawer.page, drawer.pressed);
    esp_cache_msync(out, DRAWER_LAYER_BYTES, ESP_CACHE_MSYNC_FLAG_DIR_C2M);
    drawer.cached_page[i] = drawer.page;
    drawer.cached_sheet[i] = drawer.sheet;
    drawer.cached_head[i] = drawer.g.head;
    drawer.cached_pressed[i] = drawer.pressed;
    drawer.cache_slot = i;
    return out;
}
static bool drawer_frame(pocket_display_esp_dpi *d, bool painted)
{
    if (painted)
        drawer.shade_valid = false; /* guest-owned picture changed since the last snapshot */
    if (!drawer.active)
        return false;
    /* Home may update under the modal (wheel settling/page commit/USB state).
     * Remember it, but don't blend the background again on every such frame. */
    if (drawer.shade_dirty) {
        bake_shade();
        drawer.shade_dirty = false;
    }
    int dest = drawer.want ? drawer.g.body : 0;
    int64_t elapsed = esp_timer_get_time() - drawer.began;
    int delta = drawer.want ? drawer.g.body : -drawer.g.body;
    int visible = drawer.from + (int)(delta * (elapsed > DRAWER_TRAVEL_US ? DRAWER_TRAVEL_US : elapsed) /
                                      DRAWER_TRAVEL_US);
    if (drawer.want && visible > dest)
        visible = dest;
    if (!drawer.want && visible < dest)
        visible = dest;
    if (!visible && !drawer.want) {
        drawer.active = false;
        /* The guest owns s_back, still containing the complete up-to-date home.
         * Seed the next retired backing in full (it previously held the overlay). */
        if (swap_frame(0, MP_PANEL_HEIGHT, drawer.rot) == ESP_OK) {
            pocket_rect full = {
                .struct_size = sizeof(full), .width = MP_PANEL_WIDTH, .height = MP_PANEL_HEIGHT};
            repair(d, s_back, s_front, full);
            s_previous_damage = full;
            pocket_display_esp_dpi_set_back_buffer(d, s_back);
        } else
            pocket_display_esp_dpi_invalidate(d);
        return true;
    }
    if (visible == drawer.visible && !drawer.repaint)
        return true;
    drawer.visible = visible;
    drawer.repaint = false;
    uint16_t *layer = sheet_layer();
    int64_t wait = mp_wheel_sample_now ? esp_timer_get_time() : 0;
    wait_for_spare();
    int64_t start = esp_timer_get_time();
    if (mp_wheel_sample_now)
        mp_wheel_sample_now->fence += (uint32_t)(start - wait);
    esp_err_t err = pocket_display_esp_dpi_blit(d, s_spare, 0, 0, drawer.shade, 0, 0, MP_PANEL_WIDTH,
                                                MP_PANEL_HEIGHT);
    if (err == ESP_OK && visible > 0) {
        mp_rect_t src = band(drawer.rot, drawer.g.body - visible, visible),
                  dst = band(drawer.rot, drawer.g.head, visible);
        err = pocket_display_esp_dpi_blit(d, s_spare, dst.x, dst.y, layer, src.x, src.y, src.w, src.h);
    }
    if (mp_wheel_sample_now) {
        mp_wheel_sample_now->mirror += esp_timer_get_time() - start;
        mp_wheel_sample_now->bytes += DRAWER_LAYER_BYTES + (unsigned)visible * drawer.g.w * 2;
    }
    if (err == ESP_OK)
        err = esp_lcd_panel_draw_bitmap(s_panel, 0, 0, MP_PANEL_WIDTH, MP_PANEL_HEIGHT, s_spare);
    if (err != ESP_OK) {
        drawer.repaint = true;
        ESP_LOGW(TAG, "drawer present: %s", esp_err_to_name(err));
        return true;
    }
    s_retire_at = __atomic_load_n(&s_epoch, __ATOMIC_ACQUIRE) + 2;
    s_spare_retired = true;
    if (mp_wheel_sample_now) {
        mp_wheel_sample_now->present_at = (uint32_t)esp_timer_get_time();
        mp_wheel_sample_now->painted = true;
    }
    xSemaphoreTake(s_front_lock, portMAX_DELAY);
    uint16_t *retired = s_front;
    s_front = s_spare;
    s_spare = retired;
    s_front_rotation = drawer.rot;
    xSemaphoreGive(s_front_lock);
    return true;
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
    if (status == POCKET_STATUS_OK && drawer_frame(d,painted)) return;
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
