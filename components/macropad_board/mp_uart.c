#include "mp_board_io.h"
#include "driver/uart.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static mp_uart_line_fn dispatch;
static void rx(void *arg)
{
    char line[64]; size_t n=0; bool discard=false;
    for (;;) {
        uint8_t c;
        if (uart_read_bytes(CONFIG_ESP_CONSOLE_UART_NUM, &c, 1, portMAX_DELAY) != 1) continue;
        if (c == '\n' || c == '\r') {
            if (n && !discard) { line[n] = 0; dispatch(line,n); }
            n=0; discard=false;
        } else if (c < 32 || c > 126 || n == sizeof(line)-1) discard=true;
        else if (!discard) line[n++]=(char)c;
    }
}
esp_err_t mp_uart_start(mp_uart_line_fn fn)
{
    if (!fn || dispatch) return ESP_ERR_INVALID_STATE;
    esp_err_t err = uart_driver_install(CONFIG_ESP_CONSOLE_UART_NUM, 256, 0, 0, NULL, 0);
    if (err != ESP_OK) return err;
    dispatch = fn;
    if (xTaskCreate(rx, "board_uart", 8192, NULL, 2, NULL) == pdPASS) return ESP_OK;
    dispatch = NULL; uart_driver_delete(CONFIG_ESP_CONSOLE_UART_NUM); return ESP_ERR_NO_MEM;
}
