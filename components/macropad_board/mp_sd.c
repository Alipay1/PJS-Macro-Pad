#include "mp_sd.h"
#include "mp_card.h"
#include "mp_bus.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef MP_SD_ROOT
#define MP_SD_ROOT "/sdcard"
#endif
/* Callers may only address a regular name below the card root. */
static bool valid_path(const char *path)
{
    if (!path || strncmp(path, MP_SD_ROOT "/", sizeof(MP_SD_ROOT)) || strlen(path) > 300) return false;
    const char *p = path + sizeof(MP_SD_ROOT);
    for (;;) {
        size_t n = strcspn(p, "/");
        if (!n || (n == 1 && *p == '.') || (n == 2 && !memcmp(p,"..",2)) || strcspn(p,"\\:") < n) return false;
        if (!p[n]) return true;
        p += n + 1;
    }
}
static esp_err_t read_mounted(const char *path, char **text, size_t *length, size_t max_length)
{
    FILE *file = fopen(path, "rb");
    if (file == NULL) {
        if (errno == EIO || errno == ENODEV) return ESP_ERR_INVALID_RESPONSE;
        return errno == ENOENT ? ESP_ERR_NOT_FOUND : ESP_FAIL;
    }
    esp_err_t err = ESP_OK;
    /* The mount lock excludes USB and other writers. Size before allocation:
     * a tiny wheel icon should not reserve the entire 2 MiB file budget. */
    struct stat st;
    size_t size = 0;
    char *buffer = NULL;
    if (fstat(fileno(file), &st) != 0) err = ESP_FAIL;
    else if (st.st_size < 0 || (uint64_t)st.st_size > max_length) err = ESP_ERR_INVALID_SIZE;
    else {
        size = (size_t)st.st_size;
        buffer = heap_caps_malloc_prefer(size + 1, 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        if (!buffer) err = ESP_ERR_NO_MEM;
        else if (fread(buffer, 1, size, file) != size || ferror(file)) err = ESP_ERR_INVALID_RESPONSE;
    }
    if (fclose(file) != 0 && err == ESP_OK) err = ESP_FAIL;
    if (err != ESP_OK) { free(buffer); return err; }
    buffer[size] = 0;
    *text = buffer;
    *length = size;
    return ESP_OK;
}

static esp_err_t finish_read(esp_err_t err, char **text, size_t *length)
{
    esp_err_t end = mp_card_fs_end();
    if (end == ESP_OK) return err;
    free(*text);
    *text = NULL;
    *length = 0;
    return end;
}

esp_err_t mp_sd_read_mounted(const char *path, const char *fallback, char **text, size_t *length, size_t limit)
{
    esp_err_t err = ESP_ERR_INVALID_ARG;
    if (!text || !length) { mp_card_fs_end(); return err; }
    *text = NULL; *length = 0;
    if (valid_path(path) && (!fallback || valid_path(fallback)) && limit && limit < SIZE_MAX) {
        const char *source = path;
        err = read_mounted(source, text, length, limit);
        if (err == ESP_ERR_NOT_FOUND && fallback) {
            source = fallback;
            err = read_mounted(source, text, length, limit);
        }
        if (err == ESP_ERR_INVALID_RESPONSE) {
            err = mp_card_retry_read();
            if (err != ESP_OK) return err;
            err = read_mounted(source, text, length, limit);
        }
    }
    err = finish_read(err, text, length);
    mp_bus_report(MP_SD, err, 1, *length);
    return err;
}
esp_err_t mp_sd_read(const char *path, char **text, size_t *length, size_t limit)
{
    if (!text || !length) return ESP_ERR_INVALID_ARG;
    *text = NULL; *length = 0;
    if (!valid_path(path) || !limit || limit == SIZE_MAX) return ESP_ERR_INVALID_ARG;
    esp_err_t err = mp_card_fs_begin();
    return err == ESP_OK ? mp_sd_read_mounted(path, NULL, text, length, limit) : err;
}
bool mp_sd_recovery_path(const char *path, bool previous, char *out, size_t size)
{
    if (!valid_path(path) || !out || !size) return false;
    const char *leaf = strrchr(path, '/') + 1;
    int n = strlen(leaf) <= 250 ? snprintf(out, size, "%s.%s", path, previous ? "prev" : "new") :
        snprintf(out, size, "%.*s.mp-%s/%s", (int)(leaf - path), path, previous ? "prev" : "new", leaf);
    return n >= 0 && (size_t)n < size;
}
/* FatFs rename does not replace an existing file. Stage and sync first; keep
 * the previous name recoverable across the two renames (or a power cut). */
esp_err_t mp_sd_replace(const char *path, const char *text, size_t length)
{
    if (!valid_path(path) || !text) return ESP_ERR_INVALID_ARG;
    char staged[308], previous[308];
    const char *leaf = strrchr(path, '/') + 1;
    /* FAT limits a component to 255 characters. For a full-length name keep
     * its recovery siblings in a reserved directory rather than truncating it. */
    bool long_name = strlen(leaf) > 250;
    char stage_dir[308], prev_dir[308];
    if (long_name) {
        int prefix = (int)(leaf - path);
        snprintf(stage_dir, sizeof(stage_dir), "%.*s.mp-new", prefix, path);
        snprintf(prev_dir, sizeof(prev_dir), "%.*s.mp-prev", prefix, path);
    }
    if (!mp_sd_recovery_path(path, false, staged, sizeof(staged)) ||
        !mp_sd_recovery_path(path, true, previous, sizeof(previous))) return ESP_ERR_INVALID_SIZE;
    esp_err_t err = mp_card_fs_begin();
    if (err != ESP_OK) return err;
    err = ESP_FAIL;
    struct stat st;
    if (long_name) {
#ifdef _WIN32
        if ((mkdir(stage_dir) != 0 && errno != EEXIST) || (mkdir(prev_dir) != 0 && errno != EEXIST)) goto done;
#else
        if ((mkdir(stage_dir, 0777) != 0 && errno != EEXIST) || (mkdir(prev_dir, 0777) != 0 && errno != EEXIST)) goto done;
#endif
    }
    bool existing = stat(path, &st) == 0;
    if (!existing && errno != ENOENT) goto done;
    if (!existing && rename(previous, path) == 0) existing = true;
    else if (!existing && errno != ENOENT) goto done;

    FILE *f = fopen(staged, "wb");
    if (!f) goto done;
    bool ok = fwrite(text, 1, length, f) == length && fflush(f) == 0 && fsync(fileno(f)) == 0;
    if (fclose(f) != 0 || !ok) goto done;
    if (existing) {
        if (unlink(previous) != 0 && errno != ENOENT) goto done;
        if (rename(path, previous) != 0) goto done;
    }
    if (rename(staged, path) != 0) {
        if (existing && rename(previous, path) != 0)
            ESP_LOGW("mp_sd", "previous file retained as %s", previous);
        goto done;
    }
    if (existing && unlink(previous) != 0) ESP_LOGW("mp_sd", "previous file retained");
    err = ESP_OK;
done:
    {
        esp_err_t unmount = mp_card_fs_end();
        if (err == ESP_OK) err = unmount;
        mp_bus_report(MP_SD, err, 2, length);
        return err;
    }
}

#ifdef MP_BOARD_HIL
/* Never modify an existing file. Verify a closed/reopened file under one lease. */
esp_err_t mp_sd_verify(uint32_t ticket)
{
    char path[64], expected[16], got[sizeof(expected)];
    snprintf(path, sizeof(path), MP_SD_ROOT "/mp-%08lx.tmp", (unsigned long)ticket);
    snprintf(expected, sizeof(expected), "MPB1-%08lx", (unsigned long)ticket);
    esp_err_t err = mp_card_fs_begin();
    if (err != ESP_OK) return err;
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0600);
    err = ESP_FAIL;
    if (fd >= 0) {
        size_t n = strlen(expected);
        bool ok = write(fd, expected, n) == n && fsync(fd) == 0;
        if (close(fd)) ok = false;
        fd = open(path, O_RDONLY);
        if (fd >= 0) {
            if (read(fd, got, sizeof(got)) != n || memcmp(got, expected, n)) ok = false;
            if (close(fd)) ok = false;
        } else ok = false;
        if (unlink(path) == 0 && ok) err = ESP_OK;
    }
    esp_err_t end = mp_card_fs_end();
    if (err == ESP_OK) err = end;
    mp_bus_send(MP_SD, (mp_board_event_t){err, 3, 0, ticket});
    return err;
}
#endif
