#include "mp_boot.h"

esp_err_t mp_boot_try(esp_err_t (*attempt)(void), void (*progress)(unsigned, void *), void *context)
{
    for (unsigned retry = 0; ; ++retry) {
        progress(retry, context);
        esp_err_t err = attempt();
        if (err == ESP_OK || retry == MP_BOOT_RETRIES) return err;
    }
}
