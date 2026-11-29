#include "mp_board_hil.h"
#include "mp_board_io.h"
#include "mp_bus.h"
#include "mp_sd.h"
#include "mp_touch.h"
#include "mp_audio.h"
#include "mp_bridge.h"
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static esp_err_t observed(mp_resource_t id, uint32_t ticket, mp_board_event_t *e)
{
    for (unsigned i=0; i<200; ++i) {
        if (mp_bus_latest(id,e) && e->ticket == ticket) return e->error;
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    return ESP_ERR_TIMEOUT;
}
void mp_board_hil_command(char *line)
{
    if (strlen(line) < 10 || line[8] != ' ' || strspn(line,"0123456789abcdef") != 8) return;
    line[8]=0; uint32_t ticket=strtoul(line,NULL,16);
    char *cmd=line+9;
    esp_err_t err=ESP_ERR_INVALID_ARG;
    mp_board_event_t e={0};
    mp_resource_t wait_for=MP_RESOURCE_COUNT;
    if (!ticket) goto reply;
    if (!strcmp(cmd,"PING")) { err=ESP_OK; e.value=1; e.detail=MP_RESOURCE_COUNT; }
#ifdef MP_HIL_KEY_CAPTURE
    else if (!strcmp(cmd,"KEYPAGE")) err=mp_bridge_route_info(&e.value,&e.detail);
    else if (!strcmp(cmd,"KEYTEST ROUTE")) err=mp_bridge_test_route(MP_TEST_ROUTE,&e.value);
    else if (!strcmp(cmd,"KEYTEST DIRECTION")) err=mp_bridge_test_route(MP_TEST_DIRECTION,&e.value);
    else if (!strcmp(cmd,"KEYTEST SEQUENCE")) err=mp_bridge_test_route(MP_TEST_SEQUENCE,&e.value);
#endif
    else if (!strcmp(cmd,"TOUCHSTAT") || !strcmp(cmd,"TOUCHERR") || !strcmp(cmd,"TOUCHEDGES")) {
        uint32_t samples, io, invalid, presses, lifts;
        mp_touch_stats(&samples,&io,&invalid,&presses,&lifts);
        err = samples ? ESP_OK : ESP_ERR_INVALID_STATE;
        if (!strcmp(cmd,"TOUCHSTAT")) { e.value=samples; e.detail=io+invalid; }
        else if (!strcmp(cmd,"TOUCHERR")) { e.value=io; e.detail=invalid; }
        else { e.value=presses; e.detail=lifts; }
    }
    else if (!strncmp(cmd,"STATE ",6)) {
        for (int i=0; i<MP_RESOURCE_COUNT; ++i) if (!strcmp(cmd+6,mp_resource_name(i))) {
            err=mp_bus_latest(i,&e) ? e.error : ESP_ERR_NOT_FOUND; break;
        }
    } else if (!strcmp(cmd,"BUTTON 1") || !strcmp(cmd,"BUTTON 0")) {
        wait_for=MP_BUTTON;
        err=mp_bus_send(wait_for,(mp_board_event_t){ESP_OK,cmd[7]-'0',1,ticket});
    } else if (!strcmp(cmd,"SDTEST")) { err=mp_sd_verify(ticket); wait_for=MP_SD; }
    else if (!strcmp(cmd,"CLICK")) { err=mp_audio_test_click(ticket); wait_for=MP_SPEAKER; }
    else if (!strcmp(cmd,"MIC")) { err=mp_audio_test_mic(ticket); wait_for=MP_MIC; }
    else if (!strcmp(cmd,"CAMERA")) { err=mp_camera_capture(NULL,NULL); }
    if (err == ESP_OK && wait_for != MP_RESOURCE_COUNT) err=observed(wait_for,ticket,&e);
reply:
    printf("MPB1 %s %s %"PRId32" %"PRId32"\n",line,esp_err_to_name(err),e.value,e.detail);
}
