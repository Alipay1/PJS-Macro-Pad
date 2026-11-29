#include "mp_input.h"
#include "mp_layout.h"
#include "mp_wheel_trace.h"
#include "mp_bus.h"
#include "services/mp_contacts.h"
#include "freertos/FreeRTOS.h"
#include "esp_timer.h"
#include "esp_log.h"

static const char *TAG = "mp_input";
static uint16_t s_rotation;
static bool s_active, s_wait_up;
static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
static mp_contacts_t pending;
static mp_contact_t latest;
static void on_touch(void *ctx, esp_event_base_t base, int32_t id, void *payload)
{
    const mp_board_event_t *e = payload;
    portENTER_CRITICAL(&lock);
    latest = (mp_contact_t){e->value, e->detail, e->value >= 0 && e->error == ESP_OK, e->error != ESP_OK};
    mp_contacts_push(&pending, latest);
    portEXIT_CRITICAL(&lock);
}
esp_err_t mp_input_subscribe(void) { return mp_bus_subscribe(MP_TOUCH, on_touch, NULL); }

void mp_input_set_rotation(uint16_t rotation)
{
    s_rotation = rotation;
    portENTER_CRITICAL(&lock);
    pending = (mp_contacts_t){.wait_lift=latest.down};
    portEXIT_CRITICAL(&lock);
    s_active = s_wait_up = false;
}

static uint32_t classes(void *context)
{
    (void)context;
    return POCKET_INPUT_CLASS_CONTACT;
}

static int32_t poll(void *context, pocket_input_frame_builder *builder)
{
    (void)context;
    if (builder == NULL || builder->struct_size < sizeof(*builder) ||
        builder->append == NULL) {
        return POCKET_STATUS_INVALID;
    }
    int64_t started = mp_wheel_sample_now ? esp_timer_get_time() : 0;
    portENTER_CRITICAL(&lock);
    mp_contact_t sample = mp_contacts_next(&pending);
    portEXIT_CRITICAL(&lock);
    bool down = sample.down;
    pocket_contact contact = {
        .struct_size = sizeof(contact),
        .surface = 0,
        .id = 0,
        .cancelled = 0,
    };
    if (down) {
        int x = 0;
        int y = 0;
        mp_layout_to_logical(s_rotation, sample.x, sample.y, &x, &y);
        contact.x = (float)x;
        contact.y = (float)y;
    }
    bool failed = sample.failed;
    /* A real contact interrupts a replay. Cancel the synthetic owner and
     * swallow this physical contact until lift; never turn it into a macro. */
    if (s_wait_up) {
        if (!down && !failed) s_wait_up = false;
        else down = false;
    }
    if (mp_wheel_sample_now) {
        bool interrupted = down || failed || s_wait_up;
#ifdef MP_BOARD_HIL
        interrupted |= mp_nav_hil_stale();
#endif
        if (interrupted) { s_wait_up = true; failed = true; }
        mp_wheel_sample_now->poll = esp_timer_get_time() - started;
        int x = 0, y = 0;
        if (mp_wheel_trace_contact(interrupted, &down, &x, &y, s_rotation)) {
            contact.x = (float)x; contact.y = (float)y;
        }
    }
    pocket_cancelled_contact cancelled = {
        .struct_size = sizeof(cancelled),
        .surface = 0,
        .id = 0,
    };
    pocket_input_frame frame = {
        .struct_size = sizeof(frame),
        .contacts = down ? &contact : NULL,
        .contact_count = down ? 1 : 0,
        .cancelled = failed && s_active ? &cancelled : NULL,
        .cancelled_count = failed && s_active ? 1 : 0,
    };
    int32_t result = builder->append(builder->context, &frame);
    if (result == POCKET_STATUS_OK) {
        if (failed && s_active) {
            ESP_LOGW(TAG, "touch contact cancelled");
        }
        s_active = down;
    }
    return result;
}

static const pocket_input_source_v1 VTABLE = {
    .struct_size = sizeof(VTABLE),
    .classes = classes,
    .poll = poll,
};

const pocket_input_source_v1 *mp_input_vtable(void)
{
    return &VTABLE;
}
