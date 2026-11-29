/* Debug UART only. The snapshot is immutable before the slow serial transfer starts. */
#include "mp_dump.h"
#ifdef MP_WIRELESS_HIL
#include "mp_wireless_hil.h"
#endif
#include "mp_display.h"
#include "mp_wheel_trace.h"
#include "mp_bridge.h"
#include "mp_layout.h"
#include "mp_board_io.h"
#ifdef MP_BOARD_HIL
#include "services/mp_board_hil.h"
#endif
#include "esp_heap_caps.h"
#include "esp_rom_crc.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "mbedtls/base64.h"
#include "miniz.h"
#include <stdlib.h>
#include <inttypes.h>
#include <stdio.h>
#include <string.h>



/* Optional navigation runs only on the UI task, not in the UART reader. */
typedef struct { uint32_t ticket; int page; esp_err_t result; } preview_t;
static QueueHandle_t s_requests, s_results;
static uint32_t s_ticket;

void mp_dump_tick_done(int32_t status)
{
    static preview_t active;
    static unsigned settling;
    if (!s_requests || !s_results) return;
    if (settling && (--settling == 0 || status != POCKET_STATUS_OK)) {
        active.result = status == POCKET_STATUS_OK ? ESP_OK : ESP_FAIL;
        xQueueOverwrite(s_results, &active);
        settling = 0;
    }
    if (xQueueReceive(s_requests, &active, 0) == pdTRUE) {
        active.result = mp_bridge_preview(active.page);
        if (active.result == ESP_OK) settling = 45; /* allow the guest wheel to settle */
        else xQueueOverwrite(s_results, &active);
    }
}

static esp_err_t select_view(int page)
{
    preview_t response, request = {.ticket = ++s_ticket, .page = page};
    xQueueOverwrite(s_requests, &request);
    TickType_t deadline = xTaskGetTickCount() + pdMS_TO_TICKS(6000);
    for (;;) {
        int32_t left = (int32_t)(deadline - xTaskGetTickCount());
        if (left <= 0 || xQueueReceive(s_results, &response, (TickType_t)left) != pdTRUE) return ESP_ERR_TIMEOUT;
        if (response.ticket == request.ticket) return response.result;
    }
}

typedef struct { const char *token; unsigned seq; } wire_t;

/* The P4 ROM deflater writes blocks; split them into log-safe serial lines.
 * Its work area and the immutable snapshot exist only for this request. */
static mz_bool write_block(const void *data, int len, void *ctx)
{
    const uint8_t *p = data;
    wire_t *wire = ctx;
    while (len > 0) {
        unsigned char ascii[1025];
        size_t length, take = len > 768 ? 768 : (size_t)len;
        if (mbedtls_base64_encode(ascii, sizeof(ascii), &length, p, take) != 0) return 0;
        printf("MPD1 %s Z %u %.*s\n", wire->token, wire->seq++, (int)length, ascii);
        p += take;
        len -= take;
    }
    return 1;
}

static void send_frame(const char *token)
{
    const size_t bytes = MP_PANEL_WIDTH * MP_PANEL_HEIGHT * sizeof(uint16_t);
    uint16_t *pixels = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    uint16_t rotation;
    esp_err_t result = pixels ? mp_display_snapshot(pixels, bytes, &rotation) : ESP_ERR_NO_MEM;
    if (result != ESP_OK) {
        printf("MPD1 %s ERR %s\n", token, esp_err_to_name(result));
        free(pixels);
        return;
    }
    printf("MPD1 %s BEGIN %u %u %u\n", token, MP_PANEL_WIDTH, MP_PANEL_HEIGHT, rotation);
    uint32_t crc = esp_rom_crc32_le(0, (const uint8_t *)pixels, bytes);
    tdefl_compressor *deflater = heap_caps_malloc(sizeof(*deflater), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    wire_t wire = { .token = token };
    tdefl_status status = deflater ? tdefl_init(deflater, write_block, &wire, TDEFL_WRITE_ZLIB_HEADER | 32)
                                   : TDEFL_STATUS_BAD_PARAM;
    for (size_t offset = 0; status == TDEFL_STATUS_OKAY && offset < bytes;) {
        size_t take = bytes - offset > 16384 ? 16384 : bytes - offset;
        status = tdefl_compress_buffer(deflater, (const uint8_t *)pixels + offset, take,
                                      offset + take == bytes ? TDEFL_FINISH : TDEFL_NO_FLUSH);
        offset += take;
        vTaskDelay(1);
    }
    if (status == TDEFL_STATUS_DONE) printf("MPD1 %s END %08" PRIx32 "\n", token, crc);
    else printf("MPD1 %s ERR %s\n", token, deflater ? "compression" : "ESP_ERR_NO_MEM");
    free(deflater);
    free(pixels);
}

static void dispatch(char *line, size_t n)
{
#ifdef MP_BOARD_HIL
    if (!strncmp(line, "MPUI ", 5)) {
        int x,y; char tail;
        if (!strcmp(line+5,"STATE")) mp_bridge_ui_report(-1);
        else if (sscanf(line+5,"FILE %6d%c",&x,&tail)==1 && x>=0) mp_bridge_ui_report(x);
        else if (sscanf(line+5,"PERF %4d %4d%c",&x,&y,&tail)==2) mp_ui_hil_tap(x,y,true);
        else if (sscanf(line+5,"%4d %4d%c",&x,&y,&tail)==2) mp_ui_hil_tap(x,y,false);
        else puts("MPUI REJECT");
        return;
    }
    if (!strncmp(line, "MPB1 ", 5)) { mp_board_hil_command(line + 5); return; }
    if (n == 7 && !memcmp(line, "MPNAV ", 6)) { mp_nav_hil_command(line[6]); return; }
#endif
#ifdef MP_WIRELESS_HIL
    if (n > 5 && !memcmp(line, "MPWL ", 5)) {
        line[n] = 0;
        mp_wireless_hil_command(line + 5);
    }
#endif
#ifdef MP_HIL_SETTINGS
    if (n == 7 && !memcmp(line, "MPSET ", 6)) {
        int c = line[6] == 'R' ? MP_SETTINGS_MSC : line[6] == 'S' ? MP_SETTINGS_SAVE :
                line[6] == 'L' ? MP_SETTINGS_LOAD : line[6] == 'B' ? MP_SETTINGS_SLIDER :
                line[6] == 'W' ? MP_SETTINGS_WIFI : -1;
        esp_err_t err = c < 0 ? ESP_ERR_INVALID_ARG : select_view(-1);
        if (err == ESP_OK) err = mp_bridge_test_settings(c);
        printf("MPSET %c %s\n", line[6], esp_err_to_name(err));
    }
#endif
    if (n == 7 && !memcmp(line, "MPWHEEL", 7)) {
        if (mp_wheel_trace_request() != ESP_OK) puts("MPW1 BUSY");
    }
    if (n >= 15 && !memcmp(line, "MPDUMP ", 7)) {
        line[n] = 0;
        const char *option = n == 15 ? "" : line + 16;
        bool valid = n == 15 || line[15] == ' ';
        line[15] = 0;
        const char *token = line + 7;
        if (valid && strspn(token, "0123456789abcdef") == 8) {
            esp_err_t err = ESP_OK;
            if (!strcmp(option, "S")) err = select_view(-1);
            else if (*option == 'P' && option[1] && strspn(option+1,"0123456789") == strlen(option+1)) {
                unsigned long page = strtoul(option+1, NULL, 10);
                err = page <= UINT16_MAX ? select_view((int)page) : ESP_ERR_INVALID_ARG;
            } else if (*option) err = ESP_ERR_INVALID_ARG;
            if (err == ESP_OK) send_frame(token);
            else printf("MPD1 %s ERR %s\n", token, esp_err_to_name(err));
        }
    }
}

esp_err_t mp_dump_start(void)
{
    /* Leave UART0 baud, pins, console logging and the USB HID/MSC port alone. */
    s_requests = xQueueCreate(1, sizeof(preview_t));
    s_results = xQueueCreate(1, sizeof(preview_t));
    esp_err_t err = s_requests && s_results ? mp_uart_start(dispatch) : ESP_ERR_NO_MEM;
    if (err != ESP_OK) {
        if (s_requests) vQueueDelete(s_requests);
        if (s_results) vQueueDelete(s_results);
        s_requests = s_results = NULL;
        return err;
    }
    return ESP_OK;
}
