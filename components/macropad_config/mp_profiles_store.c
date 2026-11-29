#include "mp_profiles_store.h"
#include "mp_card.h"
#include "mp_mem.h"
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

bool mp_profile_valid(const char *key)
{
    if (!key) return false;
    if (!strcmp(key, MP_PROFILE_LEGACY)) return true;
    if (strncmp(key, MP_PROFILE_DIR "/", sizeof(MP_PROFILE_DIR))) return false;
    const char *name = key + sizeof(MP_PROFILE_DIR), *ext = strrchr(name, '.');
    if (!ext || (strcasecmp(ext, ".yaml") && strcasecmp(ext, ".yml")) || strlen(name) > 255) return false;
    for (const unsigned char *p = (const unsigned char *)name; *p; ++p)
        if (*p < 32 || strchr("/\\:\"*?<>|", *p)) return false;
    return true;
}
esp_err_t mp_profile_path(const char *key, char path[MP_PROFILE_PATH_SIZE])
{
    if (!path || !mp_profile_valid(key)) return ESP_ERR_INVALID_ARG;
    snprintf(path, MP_PROFILE_PATH_SIZE, MP_CONFIG_ROOT "/%s", key);
    return ESP_OK;
}
void mp_profile_list_free(mp_profile_list_t *list)
{
    for (size_t i = 0; i < list->count; ++i) free(list->keys[i]);
    free(list->keys); *list = (mp_profile_list_t){0};
}
static esp_err_t append(mp_profile_list_t *list, size_t *capacity, const char *key)
{
    if (list->count == *capacity) {
        size_t n = *capacity ? *capacity * 2 : 8;
        if (n < *capacity || n > SIZE_MAX / sizeof(*list->keys)) return ESP_ERR_NO_MEM;
        void *next = mp_realloc(list->keys, n * sizeof(*list->keys));
        if (!next) return ESP_ERR_NO_MEM;
        list->keys = next; *capacity = n;
    }
    char *copy = mp_malloc(strlen(key) + 1);
    if (!copy) return ESP_ERR_NO_MEM;
    list->keys[list->count++] = strcpy(copy, key);
    return ESP_OK;
}
static int compare(const void *a, const void *b)
{
    const char *left = *(const char *const *)a, *right = *(const char *const *)b;
    int delta = strcasecmp(left, right);
    return delta ? delta : strcmp(left, right);
}
esp_err_t mp_profile_list(mp_profile_list_t *out)
{
    if (!out) return ESP_ERR_INVALID_ARG;
    *out = (mp_profile_list_t){0};
    esp_err_t err = mp_card_fs_begin();
    if (err != ESP_OK) return err;
    size_t capacity = 0; struct stat st;
    const char *legacy = MP_CONFIG_ROOT "/" MP_PROFILE_LEGACY;
    int rc = stat(legacy, &st);
    if (rc && errno == ENOENT) rc = stat(MP_CONFIG_ROOT "/" MP_PROFILE_LEGACY ".prev", &st);
    if (!rc && S_ISREG(st.st_mode)) err = append(out, &capacity, MP_PROFILE_LEGACY);
    else if (rc && errno != ENOENT) err = ESP_FAIL;
    size_t first = out->count;
    DIR *dir = err == ESP_OK ? opendir(MP_CONFIG_ROOT "/" MP_PROFILE_DIR) : NULL;
    if (!dir && err == ESP_OK && errno != ENOENT) err = ESP_FAIL;
    while (dir && err == ESP_OK) {
        errno = 0; struct dirent *entry = readdir(dir);
        if (!entry) { if (errno) err = ESP_FAIL; break; }
        char key[MP_PROFILE_KEY_MAX + 1], path[MP_PROFILE_PATH_SIZE];
        if (snprintf(key,sizeof(key), MP_PROFILE_DIR "/%s",entry->d_name) >= (int)sizeof(key) ||
            mp_profile_path(key,path) != ESP_OK) continue;
        if (stat(path, &st)) { err = ESP_FAIL; break; }
        if (S_ISREG(st.st_mode)) err = append(out, &capacity, key);
    }
    if (dir && closedir(dir)) err = ESP_FAIL;
    esp_err_t end = mp_card_fs_end();
    if (end != ESP_OK) err = end;
    if (err != ESP_OK) mp_profile_list_free(out);
    else if (out->count > first + 1) qsort(out->keys + first, out->count - first, sizeof(*out->keys), compare);
    return err;
}
