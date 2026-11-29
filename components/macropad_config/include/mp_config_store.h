/* Loads macropad.yaml from the TF card and keeps the last valid copy in a
 * flash slot. Two slots alternate so a failed write never destroys the copy
 * the device booted from. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "mp_config.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MP_CONFIG_SD_PATH "/sdcard/macropad.yaml"

typedef enum {
    MP_CONFIG_SOURCE_NONE = 0,
    MP_CONFIG_SOURCE_SDCARD,
    MP_CONFIG_SOURCE_FLASH,
} mp_config_source_t;

typedef struct {
    mp_config *config;
    mp_config_source_t source;
    uint32_t generation;
} mp_config_load_result_t;

/* Mounts the card, reads the file into a heap buffer, unmounts. *text and
 * *length are owned by the caller when ESP_OK is returned. */
esp_err_t mp_config_read_sdcard(char **text, size_t *length, mp_config_diag_t *diag);

/* Writes the complete live key table and brightness as macropad.yaml. */
esp_err_t mp_config_save_sdcard(const mp_config *config, uint8_t brightness);

/* Consumes a successful mp_card_boot_mount/fs_begin, unmounting before parsing. */
esp_err_t mp_config_load_mounted(const mp_config *base, mp_config_load_result_t *out, mp_config_diag_t *diag);

/* Reload path: card only; the caller keeps the old snapshot on failure. */
esp_err_t mp_config_reload(const mp_config *base, mp_config_load_result_t *out, mp_config_diag_t *diag);

/* Writes the text into the inactive slot and verifies it by reading back. */
esp_err_t mp_config_store_backup(const char *text, size_t length);

/* Generic card file access (settings and other small files). Both mount the
 * card for the operation and unmount it afterwards. */
esp_err_t mp_store_read_file(const char *path, char **text, size_t *length, size_t max_length);

/* Reads the newest valid copy without touching the card. */
esp_err_t mp_config_load_backup(const mp_config *base, mp_config_load_result_t *out, mp_config_diag_t *diag);

#ifdef __cplusplus
}
#endif
