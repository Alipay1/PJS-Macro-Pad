/* Wheel drag timing and, in HIL builds, taps on resolved navigation controls. */
#include "mp_wheel_trace.h"
#include "mp_layout.h"
#include "mp_bridge.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

enum { DRAG = 18, N = DRAG + 31 };
typedef struct { char op; int x,y; uint64_t epoch; } trace_request_t;
static QueueHandle_t s_request;
static mp_wheel_sample s_samples[N];
mp_wheel_sample *mp_wheel_sample_now;
static int s_i = -1;
static bool s_cancel;
static int64_t s_start, s_epoch, s_last;
static uint32_t s_action_count;

void mp_wheel_trace_init(void) { s_request = xQueueCreate(1, sizeof(trace_request_t)); }
static esp_err_t post(char op)
{
    trace_request_t request = {.op=op};
    return s_request && xQueueSend(s_request, &request, 0) ? ESP_OK : ESP_ERR_INVALID_STATE;
}
esp_err_t mp_wheel_trace_request(void) { return post('W'); }

#ifdef MP_BOARD_HIL
enum { TAP_DOWN = 3, TAP_FRAMES = 8 };
static char s_op;
static trace_request_t s_ui_tap;
static bool ui_op(void) { return s_op=='T' || s_op=='P'; }
void mp_ui_hil_tap(int x, int y, bool profile)
{
    trace_request_t req = {.op=profile?'P':'T',.x=x,.y=y};
    if (!mp_bridge_ui_tap_allowed(x,y,&req.epoch)) { puts("MPUI REJECT"); return; }
    if (!s_request || xQueueSend(s_request,&req,0)!=pdTRUE) puts("MPUI BUSY");
}
static mp_nav_probe_t s_origin;

static void nav_report(char op)
{
    mp_nav_probe_t state;
    esp_err_t err = mp_bridge_nav_probe('S', &state);
    if (err != ESP_OK) printf("MPN1 ERR %s\n", esp_err_to_name(err));
    else printf("MPN1 END %c %s %u %u %u %" PRIu32 "\n", op, state.id, (unsigned)state.page + 1,
                (unsigned)state.back, (unsigned)state.forward, state.actions);
}

void mp_nav_hil_command(char op)
{
    if (op == 'S') nav_report(op);
    else if (op != 'B' && op != 'F' && op != 'G') puts("MPN1 ERR ESP_ERR_INVALID_ARG");
    else if (post(op) != ESP_OK) puts("MPN1 BUSY");
}

bool mp_nav_hil_stale(void)
{
    if (s_op == 'W' || s_i < 0 || s_i > TAP_DOWN) return false;
    if (ui_op()) {
        uint64_t epoch; return !mp_bridge_ui_tap_allowed(s_ui_tap.x,s_ui_tap.y,&epoch) || epoch != s_ui_tap.epoch;
    }
    mp_nav_probe_t live;
    return mp_bridge_nav_probe('S', &live) != ESP_OK || live.generation != s_origin.generation ||
           live.page != s_origin.page || live.rotation != s_origin.rotation;
}
#endif

void mp_wheel_trace_before(void)
{
    trace_request_t req;
    if (s_i < 0 && s_request && xQueueReceive(s_request, &req, 0)) {
        char request=req.op;
        if (request!='T' && request!='P' && !mp_bridge_trace_ready()) { puts(request == 'W' ? "MPW1 BUSY" : "MPN1 BUSY"); return; }
#ifdef MP_BOARD_HIL
        s_op = request;
        if (ui_op()) s_ui_tap=req;
        else if (s_op != 'W') {
            esp_err_t err = mp_bridge_nav_probe(s_op, &s_origin);
            if (err != ESP_OK) { printf("MPN1 ERR %s\n", esp_err_to_name(err)); return; }
        }
#endif
        mp_bridge_stats_t counters;
        mp_bridge_stats(&counters);
        s_action_count = counters.actions;
        s_i = 0; s_cancel = false;
        s_epoch = esp_timer_get_time(); s_last = s_epoch;
        memset(s_samples, 0, sizeof(s_samples));
    }
    if (s_i < 0) return;
    mp_wheel_sample_now = &s_samples[s_i];
    s_start = esp_timer_get_time();
    mp_wheel_sample_now->interval = s_start - s_last;
    s_last = s_start;
}

bool mp_wheel_trace_contact(bool touched, bool *down, int *x, int *y, uint16_t rotation)
{
    if (!mp_wheel_sample_now) return false;
    if (touched) s_cancel = true;
    if (s_cancel) { *down = false; return true; }
#ifdef MP_BOARD_HIL
    if (s_op != 'W') {
        *down = s_i < TAP_DOWN;
        *x = ui_op() ? s_ui_tap.x : s_origin.target.x + s_origin.target.w / 2;
        *y = ui_op() ? s_ui_tap.y : s_origin.target.y + s_origin.target.h / 2;
        return true;
    }
#endif
    mp_nav_layout_t nav;
    mp_layout_nav(rotation, &nav);
    *down = s_i < DRAG + 1;
    if (*down) {
        *x = nav.wheel.x + nav.wheel.w / 2 - (s_i * nav.wheel_pitch * 14 / (10 * DRAG));
        *y = nav.wheel.y + nav.wheel.h / 2;
    }
    return true;
}

void mp_wheel_trace_after(int32_t status)
{
    if (!mp_wheel_sample_now) return;
    mp_wheel_sample_now->tick = esp_timer_get_time() - s_start;
    /* Store low-32 timestamps during the tick; subtraction is wrap-safe for this trace. */
    if (mp_wheel_sample_now->painted) mp_wheel_sample_now->present_at -= (uint32_t)s_epoch;
    mp_wheel_sample_now = NULL;
#ifdef MP_BOARD_HIL
    if (s_op == 'P') {
        if (s_cancel || status) { puts("MPUI CANCEL"); s_i=-1; return; }
        if (++s_i < N) return;
        /* Do not print during the timed gesture. 'present_at' is LCD submit,
         * not guest ticks; zero means the tick submitted no new pixels. */
        for (int i=0; i<N; ++i) {
            const mp_wheel_sample *f=&s_samples[i];
            printf("MPPF F %d %lu %lu %lu %lu %lu %lu %lu %lu\n",i,(unsigned long)f->interval,
                   (unsigned long)f->tick,(unsigned long)f->guest,(unsigned long)f->poll,(unsigned long)f->fence,
                   (unsigned long)f->mirror,(unsigned long)f->bytes,(unsigned long)f->present_at);
        }
        printf("MPPF END %d %d\n",s_ui_tap.x,s_ui_tap.y); s_i=-1; return;
    }
    if (s_op == 'T') {
        if (s_cancel || status) { puts("MPUI CANCEL"); s_i=-1; }
        else if (++s_i == TAP_DOWN+1) { printf("MPUI END %d %d\n",s_ui_tap.x,s_ui_tap.y); s_i=-1; }
        return;
    }
    if (s_op != 'W') {
        if (s_cancel || status) { puts("MPN1 CANCEL"); s_i = -1; }
        else if (++s_i == TAP_FRAMES) { nav_report(s_op); s_i = -1; }
        return;
    }
#endif
    if (s_cancel || status) { puts("MPW1 CANCEL"); s_i = -1; return; }
    if (++s_i < N) return;
    mp_bridge_stats_t counters;
    mp_bridge_stats(&counters);
    if (counters.actions != s_action_count) { puts("MPW1 CANCEL"); s_i = -1; return; }
    for (int i = 0; i < N; ++i) {
        const mp_wheel_sample *f = &s_samples[i];
        printf("MPW1 F %d %lu %lu %lu %lu %lu %lu %lu %lu\n",i,(unsigned long)f->interval,(unsigned long)f->tick,
            (unsigned long)f->guest,(unsigned long)f->poll,(unsigned long)f->fence,(unsigned long)f->mirror,
            (unsigned long)f->bytes,(unsigned long)f->present_at);
    }
    printf("MPW1 END %u\n", (unsigned)mp_bridge_page() + 1);
    s_i = -1;
}
