#pragma once
#include "esp_err.h"
#include <stdbool.h>
#include <stddef.h>

#ifndef MP_CONFIG_ROOT
#define MP_CONFIG_ROOT "/sdcard"
#endif
#define MP_PROFILE_LEGACY "macropad.yaml"
#define MP_PROFILE_DIR "configs"
#define MP_PROFILE_KEY_MAX (sizeof(MP_PROFILE_DIR) + 255) /* relative name incl. directory, excl. NUL */
#define MP_PROFILE_PATH_SIZE (sizeof(MP_CONFIG_ROOT) + MP_PROFILE_KEY_MAX + 1)
typedef struct { char **keys; size_t count; } mp_profile_list_t;

/* Only the legacy root file and direct YAML children of configs/ are selectable. */
bool mp_profile_valid(const char *key);
esp_err_t mp_profile_path(const char *key, char path[MP_PROFILE_PATH_SIZE]);
esp_err_t mp_profile_list(mp_profile_list_t *out);
void mp_profile_list_free(mp_profile_list_t *list);
