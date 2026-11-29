/* Immutable, generational macropad configuration built from macropad.yaml. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "mp_layout.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MP_CONFIG_MAX_BYTES (64 * 1024)
#define MP_MAX_KEYS_PER_PAGE 64
#define MP_MAX_BUTTONS 512
#define MP_MAX_LABEL_BYTES 96
#define MP_MAX_PAGE_ID_BYTES 32
#define MP_MAX_TITLE_BYTES 64
#define MP_MAX_ICON_PATH_BYTES 191
#define MP_CONFIG_DEFAULT_BRIGHTNESS 100
#define MP_KEYBOARD_KEYS 6
#define MP_SEQUENCE_MAX_STEPS 32
#define MP_KEYBOARD_REPORT_SIZE 8
#define MP_CONSUMER_REPORT_SIZE 2
#define MP_KEYBOARD_REPORT_ID 1
#define MP_CONSUMER_REPORT_ID 2

typedef enum {
    MP_ACTION_TAP,
    MP_ACTION_HOLD,
    MP_ACTION_CONSUMER,
    MP_ACTION_GOTO,
    MP_ACTION_SEQUENCE,
} mp_action_kind_t;

typedef struct {
    uint8_t usage;
    bool down;
} mp_key_edge_t;

typedef struct {
    mp_action_kind_t kind;
    /* Value-owned: overlays and both asynchronous HID queues copy actions. */
    union {
        struct {
            uint8_t modifiers; /* bit 0..7 = left ctrl .. right GUI */
            uint8_t keys[MP_KEYBOARD_KEYS];
            uint8_t key_count;
        };
        uint16_t consumer;
        uint16_t target_page;
        struct {
            uint8_t count;
            mp_key_edge_t steps[MP_SEQUENCE_MAX_STEPS];
        } sequence;
    };
} mp_action_t;

typedef struct {
    uint8_t row;
    uint8_t col;
    bool highlight;     /* effective idle style */
    bool has_highlight; /* preserve an explicit true/false when saving YAML */
    char label[MP_MAX_LABEL_BYTES + 1];
    mp_action_t action;
} mp_key_t;

typedef enum {
    MP_ICON_DEFAULT,
    MP_ICON_ASCII,
    MP_ICON_IMAGE,
} mp_icon_mode_t;

typedef struct {
    mp_icon_mode_t mode;
    char value; /* MP_ICON_ASCII: one ASCII letter */
    char path[MP_MAX_ICON_PATH_BYTES + 1]; /* MP_ICON_IMAGE: absolute SD path */
} mp_icon_t;

typedef struct {
    char id[MP_MAX_PAGE_ID_BYTES + 1];
    char title[MP_MAX_TITLE_BYTES + 1];
    uint32_t color; /* RGB, used only when has_color is true */
    bool has_color;
    mp_icon_t icon;
    uint8_t rows;
    uint8_t cols;
    uint16_t key_count;
    mp_key_t *keys; /* owned by the config's key pool */
} mp_page_t;

typedef struct mp_config mp_config;

typedef struct {
    int line;
    int col;
    char path[96];
    char message[160];
} mp_config_diag_t;

/* Parses and validates one document. On failure *out stays NULL and diag
 * carries the first problem found, with the YAML field path. */
esp_err_t mp_config_parse(const char *text, size_t len, mp_config **out, mp_config_diag_t *diag);

void mp_config_free(mp_config *config);

/* Parse SD/backup YAML against the firmware pages. Both start_page and goto
 * may name any page in the final catalogue. The result owns its keys. */
esp_err_t mp_config_parse_overlay(const mp_config *base, const char *text, size_t len,
                                  mp_config **out, mp_config_diag_t *diag);

/* Serializes the complete live key table and the supplied brightness as a
 * version-1 YAML document. The caller owns *text after ESP_OK. */
esp_err_t mp_config_serialize(const mp_config *config, uint8_t brightness,
                              char **text, size_t *length);

uint32_t mp_config_generation(const mp_config *config);
void mp_config_set_generation(mp_config *config, uint32_t generation);
uint16_t mp_config_rotation(const mp_config *config);
uint8_t mp_config_brightness(const mp_config *config);
uint16_t mp_config_page_count(const mp_config *config);
uint16_t mp_config_start_page(const mp_config *config);
uint16_t mp_config_button_count(const mp_config *config);

/* Row-major shortcuts resolved against the final, merged page catalogue. */
typedef struct {
    uint8_t rows, cols;
    uint16_t count;
    const uint16_t *targets; /* NULL: implicit catalogue order */
} mp_navigation_t;
const mp_navigation_t *mp_config_navigation(const mp_config *config);

const mp_page_t *mp_config_page(const mp_config *config, uint16_t index);
int mp_config_find_page(const mp_config *config, const char *id);
const mp_key_t *mp_page_key_at(const mp_page_t *page, uint8_t row, uint8_t col);

/* Fills the 8-byte keyboard report (no report ID) of an action. */
void mp_action_keyboard_report(const mp_action_t *action, uint8_t report[MP_KEYBOARD_REPORT_SIZE]);
void mp_action_consumer_report(const mp_action_t *action, uint8_t report[MP_CONSUMER_REPORT_SIZE]);

const char *mp_action_kind_name(mp_action_kind_t kind);

#ifdef __cplusplus
}
#endif
