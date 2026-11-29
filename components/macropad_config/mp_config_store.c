#include "mp_config_store.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mp_sd.h"
#include "mp_card.h"
#include "mp_mem.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "miniz.h"

static const char *TAG = "mp_config";

#define MP_SLOT_MAGIC 0x31474643u /* "CFG1" */
#define MP_SLOT_NAMED 0x32474643u /* CFG2; payload: relative key, NUL, original YAML */
#define MP_SLOT_PACKED 0x33474643u /* CFG3: key, NUL, uint32 YAML length, zlib stream */
#define MP_SLOT_A_SUBTYPE 0x40
#define MP_SLOT_B_SUBTYPE 0x41

typedef struct {
    uint32_t magic;
    uint32_t generation;
    uint32_t length;
    uint32_t payload_crc;
    uint32_t header_crc;
} mp_slot_header_t;

static uint32_t crc32_bytes(const void *data, size_t length)
{
    const uint8_t *bytes = data;
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < length; i++) {
        crc ^= bytes[i];
        for (int bit = 0; bit < 8; bit++) {
            crc = (crc >> 1) ^ (0xEDB88320u & (uint32_t)(-(int32_t)(crc & 1)));
        }
    }
    return ~crc;
}

static const esp_partition_t *find_slot(uint8_t subtype)
{
    return esp_partition_find_first(ESP_PARTITION_TYPE_DATA, (esp_partition_subtype_t)subtype, NULL);
}

static bool slot_read(const esp_partition_t *partition, char **text, size_t *length,
                      uint32_t *generation, char *key)
{
    mp_slot_header_t header;
    if (partition == NULL) {
        return false;
    }
    if (esp_partition_read(partition, 0, &header, sizeof(header)) != ESP_OK) {
        return false;
    }
    if ((header.magic != MP_SLOT_MAGIC && header.magic != MP_SLOT_NAMED && header.magic != MP_SLOT_PACKED) || !header.length ||
        header.length > partition->size - sizeof(header) || header.length > MP_CONFIG_MAX_BYTES + MP_PROFILE_KEY_MAX + 1) {
        return false;
    }
    uint32_t header_crc = crc32_bytes(&header, sizeof(header) - sizeof(header.header_crc));
    if (header_crc != header.header_crc) {
        return false;
    }
    char *payload = mp_malloc(header.length + 1);
    if (payload == NULL) {
        return false;
    }
    if (esp_partition_read(partition, sizeof(header), payload, header.length) != ESP_OK) {
        free(payload);
        return false;
    }
    if (crc32_bytes(payload, header.length) != header.payload_crc) {
        free(payload);
        return false;
    }
    payload[header.length] = '\0';
    size_t skip = 0;
    if (header.magic != MP_SLOT_MAGIC) {
        const char *nul = memchr(payload, 0, header.length);
        if (!nul || !mp_profile_valid(payload)) { free(payload); return false; }
        skip = (size_t)(nul - payload) + 1;
    }
    if (skip >= header.length || header.length - skip > MP_CONFIG_MAX_BYTES) { free(payload); return false; }
    if (key) strcpy(key, skip ? payload : MP_PROFILE_LEGACY);
    *length = header.length - skip;
    if (header.magic == MP_SLOT_PACKED) {
        uint32_t raw;
        if (*length <= sizeof(raw)) { free(payload); return false; }
        memcpy(&raw, payload + skip, sizeof(raw));
        if (!raw || raw > MP_CONFIG_MAX_BYTES) { free(payload); return false; }
        char *yaml = mp_malloc(raw + 1);
        if (!yaml || tinfl_decompress_mem_to_mem(yaml,raw,payload+skip+sizeof(raw),
                *length-sizeof(raw),TINFL_FLAG_PARSE_ZLIB_HEADER) != raw) {
            free(yaml); free(payload); return false;
        }
        free(payload); payload = yaml; yaml[raw] = 0; *length = raw;
    } else if (skip) memmove(payload, payload + skip, *length + 1);
    *text = payload;
    if (generation != NULL) {
        *generation = header.generation;
    }
    return true;
}

static esp_err_t newest_slot(char **text, size_t *length, uint32_t *generation,
                             uint8_t *slot_subtype, char *key)
{
    char key_a[MP_PROFILE_KEY_MAX + 1], key_b[MP_PROFILE_KEY_MAX + 1];
    char *text_a = NULL;
    char *text_b = NULL;
    size_t len_a = 0;
    size_t len_b = 0;
    uint32_t gen_a = 0;
    uint32_t gen_b = 0;
    bool ok_a = slot_read(find_slot(MP_SLOT_A_SUBTYPE), &text_a, &len_a, &gen_a, key_a);
    bool ok_b = slot_read(find_slot(MP_SLOT_B_SUBTYPE), &text_b, &len_b, &gen_b, key_b);
    if (!ok_a && !ok_b) {
        return ESP_ERR_NOT_FOUND;
    }
    if (ok_a && (!ok_b || gen_a >= gen_b)) {
        free(text_b);
        if (key) strcpy(key, key_a);
        *text = text_a;
        *length = len_a;
        if (generation != NULL) {
            *generation = gen_a;
        }
        if (slot_subtype != NULL) {
            *slot_subtype = MP_SLOT_A_SUBTYPE;
        }
    } else {
        free(text_a);
        if (key) strcpy(key, key_b);
        *text = text_b;
        *length = len_b;
        if (generation != NULL) {
            *generation = gen_b;
        }
        if (slot_subtype != NULL) {
            *slot_subtype = MP_SLOT_B_SUBTYPE;
        }
    }
    return ESP_OK;
}

esp_err_t mp_store_read_file(const char *path, char **text, size_t *length, size_t max_length)
{
    return mp_sd_read(path, text, length, max_length);
}

static esp_err_t read_card_config(const char *key, esp_err_t mount, char **text, size_t *length, mp_config_diag_t *diag)
{
    *text = NULL;
    *length = 0;
    if (diag) memset(diag, 0, sizeof(*diag));
    char path[MP_PROFILE_PATH_SIZE] = "", prev[MP_PROFILE_PATH_SIZE + 9];
    esp_err_t err = mp_profile_path(key, path);
    if (err == ESP_OK) err = mount;
    if (mount == ESP_OK) {
        if (err == ESP_OK && mp_sd_recovery_path(path, true, prev, sizeof(prev)))
            err = mp_sd_read_mounted(path, prev, text, length, MP_CONFIG_MAX_BYTES);
        else { mp_card_fs_end(); err = ESP_ERR_INVALID_ARG; }
    }
    if (err != ESP_OK && diag != NULL) {
        snprintf(diag->path, sizeof(diag->path), "%.95s", path);
        if (mount != ESP_OK) snprintf(diag->message, sizeof(diag->message), "TF mount: %s", esp_err_to_name(mount));
        else if (err == ESP_ERR_NOT_FOUND) snprintf(diag->message, sizeof(diag->message), "file not found");
        else if (err == ESP_ERR_INVALID_SIZE) snprintf(diag->message, sizeof(diag->message), "file is larger than %d bytes", MP_CONFIG_MAX_BYTES);
        else snprintf(diag->message, sizeof(diag->message), "TF card read failed: %s", esp_err_to_name(err));
    }
    return err;
}

esp_err_t mp_config_save_sdcard(const char *key, const mp_config *config, uint8_t brightness)
{
    char *text = NULL;
    size_t length = 0;
    char path[MP_PROFILE_PATH_SIZE];
    esp_err_t err = mp_profile_path(key, path);
    if (err == ESP_OK) err = mp_config_serialize(config, brightness, &text, &length);
    if (err != ESP_OK) {
        return err;
    }
    err = mp_sd_replace(path, text, length);
    if (err == ESP_OK && mp_config_store_backup(key, text, length) != ESP_OK)
        ESP_LOGW(TAG, "saved to TF but could not refresh flash backup");
    free(text);
    return err;
}

static esp_err_t load_from_text(const char *key, const mp_config *base, const char *text, size_t length, mp_config_source_t source,
                                mp_config_load_result_t *out, mp_config_diag_t *diag)
{
    mp_config *config = NULL;
    esp_err_t err = mp_config_parse_overlay(base, text, length, &config, diag);
    if (err != ESP_OK) {
        return err;
    }
    strcpy(out->key, key);
    out->config = config;
    out->source = source;
    if (source == MP_CONFIG_SOURCE_SDCARD) {
        /* Nothing is written for unchanged YAML. A backup failure must not
         * invalidate an otherwise good card or replace the active layout. */
        esp_err_t backup = mp_config_store_backup(key, text, length);
        if (backup != ESP_OK) ESP_LOGW(TAG, "flash backup: %s", esp_err_to_name(backup));
    }
    return ESP_OK;
}

static esp_err_t load_card_config(const char *key, const mp_config *base, mp_config_load_result_t *out,
                                  mp_config_diag_t *diag, esp_err_t mount)
{
    memset(out, 0, sizeof(*out));
    char *text = NULL;
    size_t length = 0;
    esp_err_t err = read_card_config(key, mount, &text, &length, diag);
    if (err == ESP_OK) {
        err = load_from_text(key, base, text, length, MP_CONFIG_SOURCE_SDCARD, out, diag);
        free(text);
    }
    return err;
}

esp_err_t mp_config_load_mounted(const char *key, const mp_config *base, mp_config_load_result_t *out, mp_config_diag_t *diag)
{
    if (!out) {
        mp_card_fs_end();
        return ESP_ERR_INVALID_ARG;
    }
    return load_card_config(key, base, out, diag, ESP_OK);
}

esp_err_t mp_config_reload(const char *key, const mp_config *base, mp_config_load_result_t *out, mp_config_diag_t *diag)
{
    if (!out) return ESP_ERR_INVALID_ARG;
    return load_card_config(key, base, out, diag, mp_card_fs_begin());
}

esp_err_t mp_config_load_backup(const mp_config *base, mp_config_load_result_t *out, mp_config_diag_t *diag)
{
    if (out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    memset(out, 0, sizeof(*out));
    char *text = NULL;
    size_t length = 0;
    uint32_t generation = 0;
    char key[MP_PROFILE_KEY_MAX + 1];
    esp_err_t err = newest_slot(&text, &length, &generation, NULL, key);
    if (err != ESP_OK) {
        if (diag != NULL) {
            snprintf(diag->path, sizeof(diag->path), "(flash)");
            snprintf(diag->message, sizeof(diag->message), "no valid backup copy in flash");
        }
        return err;
    }
    err = load_from_text(key, base, text, length, MP_CONFIG_SOURCE_FLASH, out, diag);
    free(text);
    if (err == ESP_OK) {
        out->generation = generation;
    }
    return err;
}

esp_err_t mp_config_store_backup(const char *key, const char *text, size_t length)
{
    if (!mp_profile_valid(key) || text == NULL || length == 0 || length > MP_CONFIG_MAX_BYTES) {
        return ESP_ERR_INVALID_ARG;
    }
    uint8_t active = 0;
    char *existing = NULL;
    size_t existing_len = 0;
    uint32_t generation = 0;
    char existing_key[MP_PROFILE_KEY_MAX + 1];
    if (newest_slot(&existing, &existing_len, &generation, &active, existing_key) == ESP_OK) {
        if (!strcmp(existing_key, key) && existing_len == length && memcmp(existing, text, length) == 0) {
            free(existing);
            return ESP_OK;
        }
        free(existing);
    }
    uint8_t target = active == MP_SLOT_A_SUBTYPE ? MP_SLOT_B_SUBTYPE : MP_SLOT_A_SUBTYPE;
    const esp_partition_t *partition = find_slot(target);
    if (partition == NULL) {
        return ESP_ERR_NOT_FOUND;
    }
    size_t prefix = strlen(key) + 1, total = prefix + length;
    size_t capacity = partition->size - sizeof(mp_slot_header_t);
    bool packed = total > capacity;
    if (capacity <= prefix + sizeof(uint32_t)) return ESP_ERR_INVALID_SIZE;
    char *payload = mp_malloc(packed ? capacity : total);
    if (!payload) return ESP_ERR_NO_MEM;
    memcpy(payload, key, prefix);
    if (packed) {
        /* A 64 KiB valid YAML plus its filename does not fit the 64 KiB raw
         * slot. Compress only this edge case. The large ROM work area must
         * be allocated explicitly rather than put on an ESP task stack. */
        tdefl_compressor *work = mp_malloc(sizeof(*work));
        if (!work) { free(payload); return ESP_ERR_NO_MEM; }
        uint32_t raw = (uint32_t)length;
        memcpy(payload + prefix, &raw, sizeof(raw));
        size_t read = length, written = capacity-prefix-sizeof(raw);
        tdefl_status status = tdefl_init(work,NULL,NULL,TDEFL_WRITE_ZLIB_HEADER | 64);
        if (status == TDEFL_STATUS_OKAY)
            status = tdefl_compress(work,text,&read,payload+prefix+sizeof(raw),&written,TDEFL_FINISH);
        free(work);
        if (status != TDEFL_STATUS_DONE || read != length) { free(payload); return ESP_ERR_INVALID_SIZE; }
        total = prefix + sizeof(raw) + written;
    } else memcpy(payload + prefix,text,length);
    mp_slot_header_t header = { .magic = packed ? MP_SLOT_PACKED : MP_SLOT_NAMED, .generation = generation + 1,
        .length = (uint32_t)total, .payload_crc = crc32_bytes(payload, total) };
    header.header_crc = crc32_bytes(&header, sizeof(header) - sizeof(header.header_crc));
    esp_err_t err = esp_partition_erase_range(partition, 0, partition->size);
    if (err == ESP_OK) err = esp_partition_write(partition, sizeof(header), payload, total);
    free(payload);
    /* Commit header last; never invalidate the other slot. */
    if (err == ESP_OK) err = esp_partition_write(partition, 0, &header, sizeof(header));
    if (err != ESP_OK) return err;
    char *verify = NULL; size_t verify_len = 0;
    if (!slot_read(partition, &verify, &verify_len, NULL, existing_key) || verify_len != length ||
        strcmp(existing_key,key) || memcmp(verify, text, length)) {
        free(verify); return ESP_ERR_INVALID_STATE;
    }
    free(verify);
    return ESP_OK;
}
