#include "mp_ui.h"

#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "miniz.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "pocket/display_esp_dpi.h"
#include "pocket/guest_idf.h"
#include "pocket/package_source.h"
#include "pocket/runner.h"
#include "pocket_runtime.h"
#include "pocket_spec.h"
#include "pocketjs_bundle_macropad_landscape.h"
#include "pocketjs_bundle_macropad_portrait.h"

#include "mp_bridge.h"
#include "mp_display.h"
#include "mp_drawer_paint.h"
#include "mp_dump.h"
#include "mp_input.h"
#include "mp_profiles.h"
#include "mp_wheel_trace.h"

static const char *TAG = "mp_ui";

#define MP_RUNTIME_HEAP_BYTES (8 * 1024 * 1024)
#define MP_GUEST_HEAP_BYTES (8 * 1024 * 1024)
/* QuickJS checks its own stack against this budget, counted from the calling
 * task's stack, so it must stay below every task that runs the guest: the
 * 128 KiB main task that boots it and the 192 KiB runner task. */
#define MP_GUEST_STACK_BYTES (96 * 1024)

typedef struct {
    pocket_runtime *runtime;
    pocket_guest_idf *guest;
    pocket_runner_t *runner;
    pocket_memory_package package;
    uint8_t *package_bytes;
    pocket_display_esp_dpi *display;
    uint16_t rotation;
} ui_ctx_t;

static ui_ctx_t s_ui;
static const pocket_guest_v1 *s_base_guest;

static int32_t guest_initialize(void *context, pocket_runtime *runtime,
                                const pocket_guest_environment *environment)
{
    int32_t status = s_base_guest->initialize(context, runtime, environment);
    if (status != 0) {
        return status;
    }
    mp_bridge_install(pocket_guest_idf_context((pocket_guest_idf *)context));
    return 0;
}

static void guest_interrupt(void *context)
{
    pocket_guest_idf_interrupt((pocket_guest_idf *)context);
}

static int32_t guest_frame(void *context, const pocket_guest_frame *frame)
{
    if (!mp_wheel_sample_now) return s_base_guest->frame(context, frame);
    int64_t start = esp_timer_get_time();
    int32_t status = s_base_guest->frame(context, frame);
    mp_wheel_sample_now->guest += esp_timer_get_time() - start;
    return status;
}

static void before_tick(void *context) { (void)context; mp_wheel_trace_before(); }

static void after_tick(int32_t status, void *context)
{
    (void)context;
    mp_display_end_frame(s_ui.display, status);
    mp_wheel_trace_after(status);
    mp_dump_tick_done(status);
}

static bool use_landscape(uint16_t rotation)
{
    return rotation == 90 || rotation == 270;
}

bool mp_ui_stop(void)
{
    if (s_ui.runner != NULL) {
        esp_err_t err = pocket_runner_stop(s_ui.runner);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "runner did not stop: %s", esp_err_to_name(err));
            return false;
        }
        s_ui.runner = NULL;
    }
    mp_display_loading_end();
    mp_display_drawer_reset();
    if (s_ui.runtime != NULL) {
        pocket_runtime_destroy(s_ui.runtime);
        s_ui.runtime = NULL;
    }
    if (s_ui.guest != NULL) {
        pocket_guest_idf_destroy(s_ui.guest);
        s_ui.guest = NULL;
    }
    /* DMA strip buffers and the PPA client are board resources, not guest
     * resources. Preserve them across same-orientation configuration reloads. */
    if (s_ui.display) pocket_display_esp_dpi_invalidate(s_ui.display);
    heap_caps_free(s_ui.package_bytes);
    s_ui.package_bytes = NULL;
    s_ui.package = (pocket_memory_package){0};
    return true;
}

uint16_t mp_ui_rotation(void) { return s_ui.rotation; }

void mp_ui_log_stats(void)
{
    if (s_ui.runner == NULL) return;
    pocket_runner_stats_t runner = { .struct_size = sizeof(runner) };
    if (pocket_runner_stats(s_ui.runner, &runner) == ESP_OK) {
        ESP_LOGI(TAG, "ui frames %" PRIu32 ", errors %" PRIu32 ", max %" PRIu32 " us",
                 runner.frames, runner.frame_errors, runner.max_frame_us);
    }
}

/* The core copies loadFontAtlas bytes. Only the drawer needs a retained
 * copy of the extended title atlas. A missing fallback never blocks boot. */
static void install_deck_fonts(const mp_config *deck, int rotation)
{
    extern const uint8_t start[] asm("_binary_deck_font_bin_start");
    extern const uint8_t end[] asm("_binary_deck_font_bin_end");
    const mp_blob_t archive = {start, (size_t)(end - start)};
    const unsigned slots[] = {1, 2, 3, 5}; /* hints/drawer, compact, small, normal/title */
    for (unsigned i = 0; i < sizeof(slots) / sizeof(slots[0]); ++i) {
        unsigned slot = slots[i];
        uint8_t *data;
        size_t bytes;
        int added = mp_font_expand(archive, mp_drawer_font(slot), deck, rotation, &data, &bytes);
        if (!added) continue;
        if (added < 0) {
            ESP_LOGW(TAG, "could not extend font %u; keeping baked glyphs", slot);
            continue;
        }
        pocket_op_arg arg = {.struct_size = sizeof(arg), .tag = POCKET_ARG_BYTES,
                             .bytes = data, .byte_length = bytes};
        pocket_result result = {.struct_size = sizeof(result)};
        int32_t status = pocket_runtime_op(s_ui.runtime, POCKET_OP_loadFontAtlas, &arg, sizeof(arg), &result);
        if (status == POCKET_STATUS_OK && result.integer) {
            ESP_LOGI(TAG, "font %u: added %d deck glyphs", slot, added);
            if (slot == 1) {
                mp_drawer_title_font(data, bytes);
                continue;
            }
        } else {
            ESP_LOGW(TAG, "font %u rejected: %" PRId32, slot, status);
        }
        free(data);
    }
}

static esp_err_t start_guest(uint16_t rotation, const mp_config *deck)
{
    if (s_ui.display && rotation != s_ui.rotation) {
        pocket_display_esp_dpi_destroy(s_ui.display); s_ui.display = NULL;
    }
    s_ui.rotation = rotation;
    esp_err_t err = ESP_OK;
    if (!s_ui.display) {
        err = mp_display_create(rotation, &s_ui.display);
        if (err != ESP_OK) return err;
    }
    mp_input_set_rotation(rotation);
    mp_bridge_set_rotation(rotation);

    const bool landscape = use_landscape(rotation);
    const pocketjs_deflated_bundle_t *bundle =
        landscape ? &pocketjs_bundle_macropad_landscape : &pocketjs_bundle_macropad_portrait;
    const pocketjs_bundle_host_contract_t *host_contract =
        landscape ? &pocketjs_bundle_macropad_landscape_contract
                  : &pocketjs_bundle_macropad_portrait_contract;
    mp_profile_view_t profile;
    if (landscape) {
        mp_profile_landscape(&profile);
    } else {
        mp_profile_portrait(&profile);
    }

    pocket_runtime_config config = {
        .struct_size = sizeof(config),
        .host_abi = profile.host_abi,
        .tick_hz = profile.tick_hz,
        .heap_limit = MP_RUNTIME_HEAP_BYTES,
        .frame_buffer_budget = mp_display_frame_buffer_bytes(),
        .profile = profile.facts,
    };
    memcpy(config.profile_hash, profile.profile_hash, sizeof(config.profile_hash));
    ESP_LOGI(TAG, "bundle %s, logical %ux%u, panel %ux%u", host_contract->target_id,
             (unsigned)host_contract->logical_width, (unsigned)host_contract->logical_height,
             (unsigned)host_contract->physical_width, (unsigned)host_contract->physical_height);

    s_ui.runtime = pocket_runtime_create(&config);
    if (s_ui.runtime == NULL) {
        return ESP_ERR_NO_MEM;
    }
    const pocket_guest_idf_config guest_config = {
        .heap_limit = MP_GUEST_HEAP_BYTES,
        .stack_limit = MP_GUEST_STACK_BYTES,
        .prefer_psram = true,
    };
    s_ui.guest = pocket_guest_idf_create(&guest_config);
    if (s_ui.guest == NULL) {
        return ESP_ERR_NO_MEM;
    }
    /* The bridge installs its namespace right after the realm exists. */
    static pocket_guest_v1 guest_vtable;
    s_base_guest = pocket_guest_idf_vtable();
    guest_vtable = *s_base_guest;
    guest_vtable.frame = guest_frame;
    guest_vtable.initialize = guest_initialize;
    int32_t status = pocket_runtime_set_guest(s_ui.runtime, &guest_vtable, s_ui.guest);
    if (status != POCKET_STATUS_OK) {
        ESP_LOGE(TAG, "set_guest: %" PRId32, status);
        return ESP_FAIL;
    }
    s_ui.package_bytes = heap_caps_malloc(bundle->unpacked_size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_ui.package_bytes) return ESP_ERR_NO_MEM;
    size_t bytes = tinfl_decompress_mem_to_mem(s_ui.package_bytes, bundle->unpacked_size,
                                               bundle->data, bundle->size, TINFL_FLAG_PARSE_ZLIB_HEADER);
    if (bytes != bundle->unpacked_size) {
        ESP_LOGE(TAG, "cannot inflate %s", host_contract->target_id);
        return ESP_ERR_INVALID_RESPONSE;
    }
    if (!mp_drawer_assets(s_ui.package_bytes,bytes)) return ESP_ERR_INVALID_RESPONSE;
    s_ui.package = (pocket_memory_package){ .data = s_ui.package_bytes, .size = bytes, .flags = 0 };
    status = pocket_runtime_set_package_source(s_ui.runtime, pocket_memory_package_vtable(), &s_ui.package);
    if (status != POCKET_STATUS_OK) {
        ESP_LOGE(TAG, "set_package_source: %" PRId32, status);
        return ESP_FAIL;
    }
    status = pocket_runtime_add_input_source(s_ui.runtime, mp_input_vtable(), NULL);
    if (status != POCKET_STATUS_OK) {
        ESP_LOGE(TAG, "add_input_source: %" PRId32, status);
        return ESP_FAIL;
    }
    status = pocket_runtime_add_display(s_ui.runtime, pocket_display_esp_dpi_vtable(),
                                        s_ui.display, POCKET_RENDERER_SOFTWARE);
    if (status != POCKET_STATUS_OK) {
        ESP_LOGE(TAG, "add_display: %" PRId32, status);
        return ESP_FAIL;
    }
    status = pocket_runtime_boot_deferred(s_ui.runtime);
    if (status == POCKET_STATUS_OK) {
        install_deck_fonts(deck, rotation);
        status = pocket_runtime_present(s_ui.runtime);
    }
    if (status != POCKET_STATUS_OK) {
        ESP_LOGE(TAG, "boot: %" PRId32 " (%s)", status, pocket_guest_idf_error(s_ui.guest));
        return ESP_FAIL;
    }

    pocket_runner_config_t runner_config;
    pocket_runner_config_defaults(&runner_config);
    runner_config.task_name = "pocket_ui";
    runner_config.task_stack_bytes = 192 * 1024;
    runner_config.task_priority = 4;
    runner_config.task_stack_caps = MALLOC_CAP_SPIRAM;
    runner_config.before_tick = before_tick;
    runner_config.after_tick = after_tick;
    runner_config.interrupt = guest_interrupt;
    runner_config.user_data = s_ui.guest;
    err = pocket_runner_start(s_ui.runtime, &runner_config, &s_ui.runner);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "runner start: %s", esp_err_to_name(err));
        return err;
    }
    return ESP_OK;
}

esp_err_t mp_ui_start(uint16_t rotation, const mp_config *deck)
{
    esp_err_t err = start_guest(rotation, deck);
    if (err != ESP_OK) mp_ui_stop();
    return err;
}
