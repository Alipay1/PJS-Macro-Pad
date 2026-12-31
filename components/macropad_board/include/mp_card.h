/* File access and USB export are mutually exclusive. All media I/O goes
 * through the ESP-IDF SDMMC and SDSPI hosts; no block callbacks here. */
#pragma once
#include <stdbool.h>
#include "esp_err.h"
#include "sdmmc_cmd.h"

/* Boot only: each failed mount/read schedules a cold retry at the next profile.
 * A successful mount transfers the same lock as mp_card_fs_begin. */
esp_err_t mp_card_boot_mount(void);
/* A successful begin holds the media lock until end (on the same task). */
esp_err_t mp_card_fs_begin(void);
esp_err_t mp_card_fs_end(void);
/* After a failed file read and fclose: replace the lease; as for begin,
 * only success leaves the lock held. Never replay a write. */
esp_err_t mp_card_retry_read(void);
/* Forget a recent mount failure so an explicit user action (save or load) is attempted at once. */
void mp_card_retry_now(void);
/* Only the AIC driver may own SDMMC during its init / retries. */
esp_err_t mp_card_set_radio_busy(bool busy);
/* The exported card has no application VFS mount. Release only after MSC
 * has deleted its storage object and will no longer use the card pointer. */
esp_err_t mp_card_usb_begin(sdmmc_card_t **out);
void mp_card_usb_end(void);
void mp_card_detect_update(void);
