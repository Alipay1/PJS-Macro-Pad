#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mp_config_store.h"
#include "mp_image.h"

static int failures;

#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

esp_err_t mp_store_read_file(const char *path, char **text, size_t *length, size_t max_length)
{
    (void)path; (void)text; (void)length; (void)max_length;
    return ESP_ERR_NOT_FOUND;
}

static uint8_t *read_fixture(const char *dir, const char *name, size_t *length)
{
    char path[512];
    if (dir) snprintf(path, sizeof(path), "%s/%s", dir, name);
    FILE *file = fopen(dir ? path : name, "rb");
    if (file == NULL) return NULL;
    fseek(file, 0, SEEK_END);
    long size = ftell(file);
    fseek(file, 0, SEEK_SET);
    if (size <= 0) { fclose(file); return NULL; }
    uint8_t *data = malloc((size_t)size);
    if (data != NULL && fread(data, 1, (size_t)size, file) != (size_t)size) {
        free(data);
        data = NULL;
    }
    fclose(file);
    *length = (size_t)size;
    return data;
}

static void test_icon(const char *dir, const char *name, bool colored_fixture)
{
    size_t length = 0;
    uint8_t *data = read_fixture(dir, name, &length);
    CHECK(data != NULL);
    if (data == NULL) return;
    mp_image_t image;
    char error[160] = "";
    esp_err_t err = mp_image_decode_icon(data, length, &image, error, sizeof(error));
    if (err != ESP_OK) printf("%s: %s\n", name, error);
    CHECK(err == ESP_OK);
    if (err == ESP_OK) {
        CHECK(image.width == MP_IMAGE_ICON_SIZE && image.height == MP_IMAGE_ICON_SIZE);
        if (colored_fixture) {
            const uint8_t *left = image.rgba + (32 * MP_IMAGE_ICON_SIZE + 16) * 4;
            const uint8_t *right = image.rgba + (32 * MP_IMAGE_ICON_SIZE + 48) * 4;
            CHECK(left[0] > 180 && left[1] < 80 && left[2] < 80 && left[3] == 255);
            CHECK(right[1] > 180 && right[0] < 80 && right[2] < 80 && right[3] == 255);
            CHECK(image.rgba[3] == 0);
        }
        mp_image_free(&image);
    }
    free(data);
}

static void test_rejections(void)
{
    const uint8_t junk[] = { 1, 2, 3, 4, 5, 6, 7, 8 };
    mp_image_t image;
    CHECK(mp_image_decode_icon(junk, sizeof(junk), &image, NULL, 0) != ESP_OK);
    CHECK(mp_image_decode_icon(NULL, 0, &image, NULL, 0) == ESP_ERR_INVALID_ARG);
    /* Valid directory, truncated DIB: do not read compression or palette fields. */
    uint8_t ico[22 + 16] = { [2] = 1, [4] = 1, [6] = 8, [7] = 8, [14] = 16, [18] = 22, [22] = 40 };
    CHECK(mp_image_decode_icon(ico, sizeof(ico), &image, NULL, 0) != ESP_OK);
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        printf("usage: %s tests/host/fixtures [SD-icon-path ...]\n", argv[0]);
        return 2;
    }
    const char *names[] = { "icon.png", "icon.jpg", "icon.gif", "icon.bmp", "icon-bmp.ico", "icon-png.ico" };
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) test_icon(argv[1], names[i], true);
    for (int i = 2; i < argc; ++i) test_icon(NULL, argv[i], false);
    test_rejections();
    if (failures) {
        printf("%d check(s) failed\n", failures);
        return 1;
    }
    printf("all image tests passed\n");
    return 0;
}
