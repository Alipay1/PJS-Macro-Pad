#pragma once
#include <stddef.h>
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
/* Bounded reads allocate a free()-able NUL-terminated buffer (also for binary data).
 * The mounted variant consumes a successful boot/begin lease, even on error. */
esp_err_t mp_sd_read(const char *path, char **out, size_t *len, size_t limit);
esp_err_t mp_sd_read_mounted(const char *path, const char *fallback, char **out, size_t *len, size_t limit);
/* FAT-safe replacement. Sibling .new and .prev names are reserved for recovery. */
bool mp_sd_recovery_path(const char *path, bool previous, char *out, size_t size);
esp_err_t mp_sd_replace(const char *path, const char *data, size_t len);
#ifdef MP_BOARD_HIL
esp_err_t mp_sd_verify(uint32_t ticket);
#endif
