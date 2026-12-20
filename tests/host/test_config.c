/* Host tests for the YAML subset, the schema and the coordinate mapping. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mp_config.h"
#include "mp_keyboard.h"
#include "mp_keynames.h"
#include "mp_layout.h"

static int failures;

#define CHECK(cond)                                                                     \
    do {                                                                                \
        if (!(cond)) {                                                                  \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                      \
            failures++;                                                                 \
        }                                                                               \
    } while (0)

static const char *sample =
    "version: 1\n"
    "start_page: edit\n"
    "display:\n"
    "  rotation: 90\n"
    "pages:\n"
    "  - id: edit\n"
    "    title: \"编辑\"\n"
    "    grid: {rows: 2, cols: 3}\n"
    "    keys:\n"
    "      - {at: [0, 0], label: \"复制\", action: {tap: [LEFT_CTRL, C]}}\n"
    "      - {at: [0, 1], label: \"粘贴\", action: {tap: [LEFT_CTRL, V]}}\n"
    "      - {at: [0, 2], label: \"保存\", action: {tap: [LEFT_CTRL, S]}}\n"
    "      - {at: [1, 0], label: \"向左（按住）\", action: {hold: [LEFT]}}\n"
    "      - {at: [1, 2], label: \"工具页\", action: {goto: tools}}\n"
    "  - id: tools\n"
    "    title: \"工具\"\n"
    "    grid: {rows: 2, cols: 2}\n"
    "    keys:\n"
    "      - {at: [0, 0], label: \"F24\", action: {tap: [\"kbd:0x73\"]}}\n"
    "      - {at: [0, 1], label: \"小键盘回车\", action: {tap: [KP_ENTER]}}\n"
    "      - {at: [1, 0], label: \"静音\", action: {consumer: MUTE}}\n"
    "      - {at: [1, 1], label: \"返回编辑\", action: {goto: edit}}\n";

static mp_config *parse_ok(const char *text)
{
    mp_config_diag_t diag;
    mp_config *config = NULL;
    esp_err_t err = mp_config_parse(text, strlen(text), &config, &diag);
    if (err != ESP_OK) {
        printf("unexpected failure at %d:%d %s: %s\n", diag.line, diag.col, diag.path,
               diag.message);
        CHECK(err == ESP_OK);
    }
    return config;
}

static void expect_error(const char *text, const char *needle)
{
    mp_config_diag_t diag;
    mp_config *config = NULL;
    esp_err_t err = mp_config_parse(text, strlen(text), &config, &diag);
    if (err == ESP_OK) {
        printf("expected an error containing '%s'\n", needle);
        failures++;
        mp_config_free(config);
        return;
    }
    if (strstr(diag.message, needle) == NULL) {
        printf("error '%s' does not mention '%s'\n", diag.message, needle);
        failures++;
    }
}

static void test_sample(void)
{
    mp_config *config = parse_ok(sample);
    if (config == NULL) {
        return;
    }
    CHECK(mp_config_page_count(config) == 2);
    CHECK(mp_config_rotation(config) == 90);
    CHECK(mp_config_start_page(config) == 0);
    CHECK(mp_config_button_count(config) == 9);
    CHECK(strcmp(mp_config_page(config, 0)->id, "edit") == 0);
    CHECK(strcmp(mp_config_page(config, 1)->id, "tools") == 0);

    const mp_page_t *edit = mp_config_page(config, 0);
    CHECK(edit->rows == 2 && edit->cols == 3);
    const mp_key_t *copy = mp_page_key_at(edit, 0, 0);
    CHECK(copy != NULL);
    if (copy != NULL) {
        CHECK(strcmp(copy->label, "复制") == 0);
        CHECK(copy->action.kind == MP_ACTION_TAP);
        uint8_t report[MP_KEYBOARD_REPORT_SIZE];
        mp_action_keyboard_report(&copy->action, report);
        const uint8_t expected[MP_KEYBOARD_REPORT_SIZE] = { 0x01, 0x00, 0x06, 0x00, 0x00, 0x00, 0x00, 0x00 };
        CHECK(memcmp(report, expected, sizeof(expected)) == 0);
    }
    CHECK(mp_page_key_at(edit, 1, 1) == NULL);

    const mp_key_t *tools_button = mp_page_key_at(edit, 1, 2);
    CHECK(tools_button != NULL && tools_button->action.kind == MP_ACTION_GOTO);
    if (tools_button != NULL) {
        CHECK(tools_button->action.target_page == 1);
    }

    const mp_page_t *tools = mp_config_page(config, 1);
    const mp_key_t *f24 = mp_page_key_at(tools, 0, 0);
    CHECK(f24 != NULL);
    if (f24 != NULL) {
        uint8_t report[MP_KEYBOARD_REPORT_SIZE];
        mp_action_keyboard_report(&f24->action, report);
        CHECK(report[0] == 0x00 && report[2] == 0x73);
    }
    const mp_key_t *mute = mp_page_key_at(tools, 1, 0);
    CHECK(mute != NULL && mute->action.kind == MP_ACTION_CONSUMER);
    if (mute != NULL) {
        uint8_t report[MP_CONSUMER_REPORT_SIZE];
        mp_action_consumer_report(&mute->action, report);
        CHECK(report[0] == 0xE2 && report[1] == 0x00);
        mp_action_consumer_report(NULL, report); /* Lift must clear the same report. */
        CHECK(report[0] == 0 && report[1] == 0);
    }
    const mp_key_t *back = mp_page_key_at(tools, 1, 1);
    CHECK(back != NULL && back->action.kind == MP_ACTION_GOTO && back->action.target_page == 0);

    const mp_key_t *hold = mp_page_key_at(edit, 1, 0);
    CHECK(hold != NULL && hold->action.kind == MP_ACTION_HOLD);
    if (hold != NULL) {
        uint8_t report[MP_KEYBOARD_REPORT_SIZE];
        mp_action_keyboard_report(&hold->action, report);
        CHECK(report[0] == 0x00 && report[2] == 0x50);
    }
    char *saved = NULL;
    size_t saved_length = 0;
    CHECK(mp_config_serialize(config, 80, &saved, &saved_length) == ESP_OK);
    if (saved != NULL) {
        mp_config *copy = parse_ok(saved);
        if (copy != NULL) {
            CHECK(mp_config_page_count(copy) == 2 && mp_config_button_count(copy) == 9);
            const mp_key_t *go = mp_page_key_at(mp_config_page(copy, 0), 1, 2);
            CHECK(go != NULL && go->action.kind == MP_ACTION_GOTO && go->action.target_page == 1);
            const mp_key_t *held = mp_page_key_at(mp_config_page(copy, 0), 1, 0);
            CHECK(held != NULL && held->action.kind == MP_ACTION_HOLD);
            mp_config_free(copy);
        }
        free(saved);
    }
    mp_config_free(config);
}

static void test_block_style(void)
{
    const char *text =
        "version: 1\n"
        "start_page: main\n"
        "pages:\n"
        "    - id: main\n"
        "      grid:\n"
        "        rows: 1\n"
        "        cols: 2\n"
        "      keys:\n"
        "        - at: [0, 0]\n"
        "          label: one\n"
        "          action:\n"
        "            tap:\n"
        "              - A\n"
        "        - at: [0, 1]\n"
        "          label: two\n"
        "          action:\n"
        "            consumer: VOLUME_UP\n";
    mp_config *config = parse_ok(text);
    if (config == NULL) {
        return;
    }
    CHECK(mp_config_page_count(config) == 1);
    const mp_page_t *page = mp_config_page(config, 0);
    CHECK(page->rows == 1 && page->cols == 2 && page->key_count == 2);
    const mp_key_t *one = mp_page_key_at(page, 0, 0);
    CHECK(one != NULL && one->action.kind == MP_ACTION_TAP && one->action.key_count == 1 &&
          one->action.keys[0] == 0x04);
    mp_config_free(config);
}

static void test_comments_and_crlf(void)
{
    const char *text =
        "# header comment\r\n"
        "version: 1\r\n"
        "start_page: main  # trailing comment\r\n"
        "pages:\r\n"
        "  - id: main\r\n"
        "    grid: {rows: 1, cols: 1}\r\n"
        "    keys:\r\n"
        "      - {at: [0, 0], label: \"x # not a comment\", action: {tap: [A]}}\r\n";
    mp_config *config = parse_ok(text);
    if (config != NULL) {
        const mp_key_t *key = mp_page_key_at(mp_config_page(config, 0), 0, 0);
        CHECK(key != NULL && strcmp(key->label, "x # not a comment") == 0);
        mp_config_free(config);
    }
}

static void test_custom_pages(void)
{
    const char *text =
        "version: 1\n"
        "start_page: one\n"
        "display: {rotation: 90, brightness: 37}\n"
        "pages:\n"
        "  - id: one\n"
        "    color: \"#12aBcF\"\n"
        "    icon: {mode: ascii, value: Q}\n"
        "    grid: {rows: 2, cols: 5}\n"
        "    keys:\n"
        "      - {at: [1, 4], label: last, action: {tap: [F22]}}\n"
        "  - id: two\n"
        "    icon: {mode: image, path: /sdcard/icons/Two.PNG}\n"
        "    grid: {rows: 1, cols: 1}\n"
        "    keys: []\n"
        "  - id: three\n"
        "    grid: {rows: 1, cols: 1}\n"
        "    keys: []\n";
    mp_config *config = parse_ok(text);
    if (config == NULL) return;
    CHECK(mp_config_brightness(config) == 37);
    const mp_page_t *one = mp_config_page(config, 0);
    CHECK(one->has_color && one->color == 0x12ABCF);
    CHECK(one->icon.mode == MP_ICON_ASCII && one->icon.value == 'Q');
    CHECK(one->rows == 2 && one->cols == 5);
    CHECK(mp_page_key_at(one, 1, 4) != NULL);
    const mp_page_t *two = mp_config_page(config, 1);
    CHECK(!two->has_color && two->icon.mode == MP_ICON_IMAGE);
    CHECK(strcmp(two->icon.path, "/sdcard/icons/Two.PNG") == 0);
    CHECK(mp_config_page(config, 2)->icon.mode == MP_ICON_DEFAULT);
    char *saved = NULL;
    size_t saved_length = 0;
    CHECK(mp_config_serialize(config, 73, &saved, &saved_length) == ESP_OK);
    CHECK(saved != NULL && saved_length > 0 && saved_length <= MP_CONFIG_MAX_BYTES);
    if (saved != NULL) {
        CHECK(strstr(saved, "brightness: 73") != NULL);
        CHECK(strstr(saved, "keys: []") != NULL);
        mp_config *copy = parse_ok(saved);
        if (copy != NULL) {
            CHECK(mp_config_brightness(copy) == 73);
            CHECK(mp_config_page_count(copy) == 3 && mp_config_button_count(copy) == 1);
            CHECK(mp_config_page(copy, 0)->color == 0x12ABCF);
            CHECK(mp_config_page(copy, 0)->icon.value == 'Q');
            CHECK(strcmp(mp_config_page(copy, 1)->icon.path, "/sdcard/icons/Two.PNG") == 0);
            const mp_key_t *key = mp_page_key_at(mp_config_page(copy, 0), 1, 4);
            CHECK(key != NULL && strcmp(key->label, "last") == 0 && key->action.keys[0] == 0x71);
            mp_config_free(copy);
        }
        free(saved);
    }
    mp_config_free(config);
}

static void test_rotation_mapping(void)
{
    int x = 0;
    int y = 0;
    for (int rotation = 0; rotation <= 270; rotation += 90) {
        int width = 0;
        int height = 0;
        mp_layout_viewport(rotation, &width, &height);
        for (int u = 0; u < MP_PANEL_WIDTH; u += 61) {
            for (int v = 0; v < MP_PANEL_HEIGHT; v += 71) {
                mp_layout_to_logical(rotation, u, v, &x, &y);
                CHECK(x >= 0 && x < width && y >= 0 && y < height);
                int bu = 0;
                int bv = 0;
                mp_layout_to_panel(rotation, x, y, &bu, &bv);
                CHECK(bu == u && bv == v);
            }
        }
    }
}

static void check_highlights(const mp_config *cfg)
{
    const mp_page_t *edit = mp_config_page(cfg, 0), *tools = mp_config_page(cfg, 1);
    const mp_key_t *home = mp_page_key_at(edit, 0, 0), *go = mp_page_key_at(edit, 1, 1);
    CHECK(home && !home->has_highlight && !home->highlight);
    CHECK(go && go->highlight && go->has_highlight && go->action.target_page == 1);
    const mp_key_t *second = mp_page_key_at(edit, 0, 1);
    CHECK(second && second->highlight);
    const mp_key_t *legacy = mp_page_key_at(tools, 0, 0), *plain = mp_page_key_at(tools, 0, 1);
    CHECK(legacy && !legacy->has_highlight && legacy->highlight);
    CHECK(plain && !plain->highlight);
    const mp_key_t *off = mp_page_key_at(mp_config_page(cfg, 2), 0, 0);
    CHECK(off && off->has_highlight && !off->highlight);
    const mp_key_t *sparse = mp_page_key_at(mp_config_page(cfg, 3), 1, 1);
    CHECK(sparse && !sparse->has_highlight && !sparse->highlight);
}

static void test_highlights(void)
{
    const char overlay[] = "version: 1\nstart_page: edit\npages:\n"
        "  - id: edit\n    grid: {rows: 2, cols: 2}\n    keys:\n"
        "      - {at: [1, 1], highlight: true, action: {goto: tools}}\n"
        "      - {at: [0, 0], action: {tap: [A]}}\n"
        "      - at: [0, 1]\n        highlight: true\n        action: {hold: [B]}\n"
        "  - id: off\n    grid: {rows: 1, cols: 1}\n    keys:\n"
        "      - {at: [0, 0], highlight: false, action: {consumer: MUTE}}\n"
        "  - id: sparse\n    grid: {rows: 2, cols: 2}\n    keys:\n"
        "      - {at: [1, 1], action: {tap: [A]}}\n";
    mp_config *base = parse_ok(sample), *cfg = NULL;
    CHECK(mp_config_parse_overlay(base, overlay, sizeof(overlay)-1, &cfg, NULL) == ESP_OK);
    mp_config_free(base);
    if (!cfg) return;
    check_highlights(cfg);
    char *saved = NULL;
    size_t size = 0;
    CHECK(mp_config_serialize(cfg, 75, &saved, &size) == ESP_OK);
    if (saved) {
        mp_config *restored = parse_ok(saved);
        if (restored) check_highlights(restored);
        mp_config_free(restored);
        free(saved);
    }
    mp_config_free(cfg);

    const char *invalid[] = {"'true'", "\"false\"", "1", "yes", "null", "[true]", "{on: true}"};
    for (size_t i = 0; i < sizeof(invalid)/sizeof(invalid[0]); ++i) {
        char doc[256];
        snprintf(doc, sizeof(doc), "version: 1\nstart_page: a\npages:\n"
                 "  - id: a\n    grid: {rows: 1, cols: 1}\n    keys:\n"
                 "      - {at: [0, 0], highlight: %s, action: {tap: [A]}}\n", invalid[i]);
        mp_config_diag_t diag;
        cfg = NULL;
        CHECK(mp_config_parse(doc, strlen(doc), &cfg, &diag) == ESP_ERR_INVALID_ARG && cfg == NULL);
        CHECK(strcmp(diag.path, "pages[0].keys[0].highlight") == 0 && diag.line == 7);
        CHECK(strstr(diag.message, "true or false") != NULL);
        mp_config_free(cfg);
    }
}

static void test_layout(void)
{
    mp_rect_t cell;
    CHECK(mp_layout_grid(0, 2, 3, NULL));
    CHECK(mp_layout_cell(0, 2, 3, 0, 0, &cell));
    CHECK(cell.w >= MP_MIN_CELL_PX && cell.h >= MP_MIN_CELL_PX);
    CHECK(mp_layout_cell(90, 2, 3, 1, 2, &cell));
    int width = 0;
    int height = 0;
    mp_layout_viewport(90, &width, &height);
    CHECK(cell.x + cell.w <= width && cell.y + cell.h <= height - MP_NAV_HEIGHT_PX);
    for (int rot = 0; rot < 360; rot += 90) {
        mp_rect_t a, b;
        mp_nav_layout_t nav;
        mp_layout_nav(rot, &nav);
        mp_layout_viewport(rot, &width, &height);
        CHECK(2 * nav.wheel.x + nav.wheel.w == width);
        CHECK(nav.wheel_slots == (width > height ? 5 : 3));
        CHECK(nav.wheel_pitch >= 54 && nav.wheel_pitch * nav.wheel_slots <= nav.wheel.w);
        CHECK(nav.counter.x == MP_MARGIN_PX && nav.gear.x + nav.gear.w == width - MP_MARGIN_PX);
        const mp_rect_t bar[] = {nav.counter, nav.back, nav.wheel, nav.forward, nav.gear};
        for (size_t i = 0; i < sizeof(bar)/sizeof(bar[0]); ++i) {
            CHECK(bar[i].w >= MP_MIN_CELL_PX && bar[i].h >= MP_MIN_CELL_PX);
            CHECK(bar[i].y >= height - MP_NAV_HEIGHT_PX && bar[i].y + bar[i].h <= height);
            if (i) CHECK(bar[i-1].x + bar[i-1].w < bar[i].x);
        }
        CHECK(mp_layout_settings_rect(rot, MP_SETTINGS_SAVE, &a));
        CHECK(mp_layout_settings_rect(rot, MP_SETTINGS_LOAD, &b));
        CHECK(mp_layout_settings_hit(rot, a.x + a.w / 2, a.y + a.h / 2) == MP_SETTINGS_SAVE);
        CHECK(mp_layout_settings_hit(rot, b.x, b.y) == MP_SETTINGS_LOAD);
        CHECK(mp_layout_settings_hit(rot, a.x + a.w + 1, b.y) == -1);
        CHECK(mp_layout_settings_rect(rot, MP_SETTINGS_BLE, &a));
        CHECK(mp_layout_settings_hit(rot, a.x + a.w / 2, a.y + a.h / 2) == MP_SETTINGS_BLE);
        CHECK(mp_layout_settings_rect(rot, MP_SETTINGS_CLOSE, &b));
        CHECK(a.y + a.h <= b.y);
        CHECK(mp_layout_settings_rect(rot, MP_SETTINGS_WIFI, &b));
        CHECK(a.y == b.y && b.x > a.x);
        CHECK(mp_layout_settings_hit(rot, b.x + b.w / 2, b.y + b.h / 2) == MP_SETTINGS_WIFI);
    }
    CHECK(mp_layout_grid(90, 6, 8, NULL)); /* Large pre-wheel layouts still fit. */

    /* Settings screen: the slider row maps x to a 10..100 percent. */
    mp_rect_t track;
    mp_layout_settings_slider(270, &track);
    CHECK(track.w > 0);
    CHECK(mp_layout_settings_hit(270, track.x, track.y) == MP_SETTINGS_SLIDER);
    CHECK(mp_layout_settings_percent(270, track.x) == 10);
    CHECK(mp_layout_settings_percent(270, track.x + track.w) == 100);
    CHECK(mp_layout_settings_percent(270, track.x + track.w / 2) >= 50);
    CHECK(mp_layout_settings_percent(270, track.x + track.w / 2) <= 60);
}

static void test_errors(void)
{
    expect_error("version: 2\nstart_page: a\npages:\n  - id: a\n    grid: {rows: 1, cols: 1}\n"
                 "    keys: []\n",
                 "version must be 1");
    expect_error("version: 1\nstart_page: missing\npages:\n  - id: a\n    grid: {rows: 1, cols: 1}\n"
                 "    keys: []\n",
                 "does not exist");
    expect_error("version: 1\nstart_page: a\npages:\n  - id: a\n    grid: {rows: 1, cols: 1}\n"
                 "    keys:\n      - {at: [0, 0], action: {goto: nowhere}}\n",
                 "does not exist");
    expect_error("version: 1\nstart_page: a\npages:\n  - id: a\n    grid: {rows: 1, cols: 1}\n"
                 "    keys:\n      - {at: [0, 0], action: {tap: [kbd:0x00]}}\n",
                 "unknown or reserved");
    expect_error("version: 1\nstart_page: a\npages:\n  - id: a\n    grid: {rows: 1, cols: 1}\n"
                 "    keys:\n      - {at: [0, 0], action: {tap: [A, B, C, D, E, F, G]}}\n",
                 "more than 6");
    expect_error("version: 1\nstart_page: a\npages:\n  - id: a\n    grid: {rows: 1, cols: 1}\n"
                 "    keys:\n      - {at: [1, 0], action: {tap: [A]}}\n",
                 "outside");
    expect_error("version: 1\nstart_page: a\npages:\n  - id: a\n    grid: {rows: 1, cols: 2}\n"
                 "    keys:\n      - {at: [0, 0], action: {tap: [A]}}\n"
                 "      - {at: [0, 0], action: {tap: [B]}}\n",
                 "already used");
    expect_error("version: 1\nstart_page: a\npages:\n  - id: a\n    grid: {rows: 1, cols: 1}\n"
                 "    keys:\n      - {at: [0, 0], action: {tap: [A, A]}}\n",
                 "duplicate key");
    expect_error("version: 1\nstart_page: a\nextra: 1\npages:\n  - id: a\n    grid: {rows: 1, cols: 1}\n"
                 "    keys: []\n",
                 "unknown field");
    expect_error("version: 1\nstart_page: a\npages:\n  - id: a\n    grid: {rows: 1, cols: 1}\n"
                 "    keys:\n      - {at: [0, 0], action: {tap: [A], hold: [B]}}\n",
                 "exactly one");
    expect_error("version: 1\nstart_page: a\npages:\n  - id: a\n    grid: {rows: 1, cols: 1}\n"
                 "    keys:\n      - {at: [0, 0], action: {consumer: UNKNOWN}}\n",
                 "unknown consumer");
    expect_error("version: 1\nstart_page: a\npages:\n  - id: a\n    grid: {rows: 1, cols: 1}\n"
                 "    keys:\n      - {at: [0, 0], action: {tap: [A]}}\n      - {at: [0, 0], action: {tap: [A]}}\n",
                 "already used");
    expect_error("version: 1\nstart_page: a\npages:\n  - &anchor id: a\n",
                 "anchors");
    expect_error("version: 1\n\tstart_page: a\n", "tab");
    expect_error("version: 1\nstart_page: a\npages: []\n", "not be empty");
    expect_error("version: 1\nstart_page: a\npages:\n  - id: a\n    grid: {rows: 9, cols: 1}\n"
                 "    keys: []\n",
                 "rows");
    expect_error("version: 1\nstart_page: a\ndisplay: {brightness: 9}\npages:\n"
                 "  - id: a\n    grid: {rows: 1, cols: 1}\n    keys: []\n", "10..100");
    expect_error("version: 1\nstart_page: a\npages:\n  - id: a\n    color: 123456\n"
                 "    grid: {rows: 1, cols: 1}\n    keys: []\n", "#RRGGBB");
    expect_error("version: 1\nstart_page: a\npages:\n  - id: a\n    icon: {mode: ascii, value: AB}\n"
                 "    grid: {rows: 1, cols: 1}\n    keys: []\n", "one ASCII letter");
    expect_error("version: 1\nstart_page: a\npages:\n  - id: a\n    icon: {mode: image, path: /sdcard/../x.png}\n"
                 "    grid: {rows: 1, cols: 1}\n    keys: []\n", "safe /sdcard/");
    expect_error("version: 1\nstart_page: a\npages:\n  - id: a\n    icon: {mode: image, path: /sdcard/x.svg}\n"
                 "    grid: {rows: 1, cols: 1}\n    keys: []\n", "PNG");
}

static void test_usage_names(void)
{
    uint16_t usage = 0;
    CHECK(mp_usage_from_key_name("left_ctrl", &usage) && usage == 0xE0);
    CHECK(mp_usage_from_key_name("KP_ENTER", &usage) && usage == 0x58);
    CHECK(mp_usage_from_key_name("kbd:0x73", &usage) && usage == 0x73);
    CHECK(mp_usage_from_key_name("F24", &usage) && usage == 0x73);
    CHECK(!mp_usage_from_key_name("kbd:0x01", &usage));
    CHECK(!mp_usage_from_key_name("kbd:0xA5", &usage));
    CHECK(mp_usage_from_key_name("kbd:0xE7", &usage) && usage == 0xE7);
    CHECK(mp_usage_from_consumer_name("MUTE", &usage) && usage == 0xE2);
    CHECK(mp_usage_from_consumer_name("volume_up", &usage) && usage == 0xE9);
    CHECK(mp_usage_key_name(0x28) != NULL);
}

static void test_builtin(const char *path, const char *example_path)
{
    FILE *f = fopen(path, "rb");
    CHECK(f != NULL);
    if (!f) return;
    char data[12000];
    size_t n = fread(data, 1, sizeof(data)-1, f);
    fclose(f); data[n] = 0;
    mp_config *cfg = parse_ok(data);
    if (!cfg) return;
    CHECK(mp_config_page_count(cfg) == 5);
    CHECK(mp_config_brightness(cfg) == 100);
    for (uint16_t i = 0; i < mp_config_page_count(cfg); i++) {
        const mp_page_t *page = mp_config_page(cfg, i);
        CHECK(page->rows == 2 && page->cols == 5 && page->key_count == 10);
        for (unsigned k = 0; k < page->key_count; ++k)
            CHECK(page->keys[k].highlight == (page->keys[k].row == 0 && page->keys[k].col == 0));
    }
    CHECK(mp_config_find_page(cfg, "media") >= 0);
    CHECK(mp_config_find_page(cfg, "web") >= 0);
    CHECK(mp_config_find_page(cfg, "slides") >= 0);
    const mp_key_t *key = mp_page_key_at(mp_config_page(cfg, 0), 0, 0);
    CHECK(key && key->action.modifiers == 1 && key->action.keys[0] == 6);
    const char *custom_text =
        "version: 1\nstart_page: custom\ndisplay: {brightness: 47}\npages:\n"
        "  - id: custom\n    grid: {rows: 1, cols: 1}\n    keys:\n"
        "      - {at: [0, 0], label: Alias, action: {goto: alias}}\n"
        "  - id: alias\n    grid: {rows: 1, cols: 1}\n    keys: []\n";
    mp_config *merged = NULL;
    CHECK(mp_config_parse_overlay(cfg, custom_text, strlen(custom_text), &merged, NULL) == ESP_OK);
    if (merged != NULL) {
        CHECK(mp_config_page_count(merged) == 7 && mp_config_button_count(merged) == 51);
        CHECK(mp_config_start_page(merged) == 5 && mp_config_brightness(merged) == 47);
        const mp_key_t *go = mp_page_key_at(mp_config_page(merged, 5), 0, 0);
        CHECK(go != NULL && go->action.target_page == 6);
        mp_config_free(merged);
    }
    const char *override_text =
        "version: 1\nstart_page: edit\npages:\n"
        "  - id: edit\n    grid: {rows: 1, cols: 1}\n    keys: []\n";
    merged = NULL;
    CHECK(mp_config_parse_overlay(cfg, override_text, strlen(override_text), &merged, NULL) == ESP_OK);
    if (merged != NULL) {
        CHECK(mp_config_page_count(merged) == 5 && mp_config_button_count(merged) == 40);
        int edit_index = mp_config_find_page(merged, "edit");
        CHECK(edit_index == 0 && mp_config_page(merged, edit_index)->rows == 1 &&
              mp_config_page(merged, edit_index)->key_count == 0);
        mp_config_free(merged);
    }
    const char *cross = "version: 1\nstart_page: media\npages:\n"
        "  - id: user\n    grid: {rows: 1, cols: 1}\n    keys:\n"
        "      - {at: [0, 0], label: Back, action: {goto: edit}}\n";
    merged = NULL;
    CHECK(mp_config_parse_overlay(cfg, cross, strlen(cross), &merged, NULL) == ESP_OK);
    if (merged) {
        CHECK(mp_config_find_page(merged, "user") == 5 && mp_config_start_page(merged) == 2);
        CHECK(mp_page_key_at(mp_config_page(merged, 5), 0, 0)->action.target_page == 0);
        CHECK(mp_config_rotation(merged) == mp_config_rotation(cfg));
        mp_config_free(merged);
    }
    char *saved = NULL;
    size_t saved_length = 0;
    CHECK(mp_config_serialize(cfg, mp_config_brightness(cfg), &saved, &saved_length) == ESP_OK);
    if (saved != NULL) {
        mp_config *copy = parse_ok(saved);
        if (copy != NULL) {
            CHECK(mp_config_button_count(copy) == 50);
            for (uint16_t i = 0; i < mp_config_page_count(copy); i++) {
                CHECK(mp_config_page(copy, i)->key_count == 10);
            }
            mp_config_free(copy);
        }
        free(saved);
    }
    /* A typo is still an error in the combined namespace; do not hand back
     * a partially merged layout or change the firmware snapshot. */
    const char *typo = "version: 1\nstart_page: edit\npages:\n"
        "  - id: tail\n    grid: {rows: 1, cols: 1}\n    keys:\n"
        "      - {at: [0, 0], label: Oops, action: {goto: typo}}\n";
    merged = NULL;
    mp_config_diag_t diag;
    CHECK(mp_config_parse_overlay(cfg, typo, strlen(typo), &merged, &diag) != ESP_OK);
    CHECK(merged == NULL && strstr(diag.message, "typo") != NULL);
    CHECK(mp_config_page_count(cfg) == 5 && mp_config_button_count(cfg) == 50);
    if (example_path) {
        FILE *example = fopen(example_path, "rb");
        CHECK(example != NULL);
        if (example) {
            n = fread(data, 1, sizeof(data), example);
            CHECK(feof(example) && !ferror(example));
            fclose(example);
            merged = NULL;
            CHECK(mp_config_parse_overlay(cfg, data, n, &merged, &diag) == ESP_OK);
            if (merged) {
                CHECK(mp_config_page_count(merged) == 7 && mp_config_button_count(merged) == 70);
                const mp_page_t *work = mp_config_page(merged, mp_config_start_page(merged));
                const mp_key_t *go = mp_page_key_at(work, 1, 2);
                CHECK(work && !strcmp(work->id, "work") && go && go->action.kind == MP_ACTION_GOTO &&
                      go->action.target_page == mp_config_find_page(merged, "media"));
                mp_config_free(merged);
            }
        }
    }
    mp_config_free(cfg);
}

/* Sparse pages spend no button budget. Exercise indices on both sides of the
 * old 32-page limit and the UI's old 8-bit page field, including a base page. */
static void test_large_catalogue(void)
{
    char *yaml = malloc(MP_CONFIG_MAX_BYTES + 1);
    CHECK(yaml != NULL);
    if (!yaml) return;
    size_t len = sprintf(yaml, "version: 1\nstart_page: p299\npages:\n");
    for (int i = 0; i < 300; ++i) {
        const char *keys = i == 0 ? "[{at: [0, 0], action: {goto: p299}}]" :
                           i == 299 ? "[{at: [0, 0], action: {goto: base}}]" : "[]";
        len += sprintf(yaml + len, "  - id: p%d\n    grid: {rows: 1, cols: 1}\n    keys: %s\n", i, keys);
    }
    mp_config *base = parse_ok("version: 1\nstart_page: base\npages:\n  - id: base\n"
                               "    grid: {rows: 1, cols: 1}\n    keys: []\n");
    mp_config *cfg = NULL;
    mp_config_diag_t diag;
    CHECK(mp_config_parse_overlay(base, yaml, len, &cfg, &diag) == ESP_OK);
    if (cfg) {
        CHECK(mp_config_page_count(cfg) == 301 && mp_config_start_page(cfg) == 300);
        CHECK(mp_config_button_count(cfg) == 2 && mp_config_find_page(cfg, "p255") == 256);
        const mp_key_t *forward = mp_page_key_at(mp_config_page(cfg, 1), 0, 0);
        const mp_key_t *back = mp_page_key_at(mp_config_page(cfg, 300), 0, 0);
        CHECK(forward && forward->action.target_page == 300 && back && back->action.target_page == 0);
        char *saved = NULL;
        size_t bytes = 0;
        CHECK(mp_config_serialize(cfg, 74, &saved, &bytes) == ESP_OK);
        mp_config *copy = NULL;
        CHECK(mp_config_parse_overlay(base, saved, bytes, &copy, &diag) == ESP_OK);
        if (copy) {
            CHECK(mp_config_page_count(copy) == 301 && mp_config_start_page(copy) == 300);
            CHECK(mp_config_brightness(copy) == 74 && mp_config_button_count(copy) == 2);
            mp_config_free(copy);
        }
        free(saved);
        mp_config_free(cfg);
    }
    mp_config_free(base);
    free(yaml);
}

typedef struct {
    uint8_t reports[MP_SEQUENCE_MAX_STEPS][MP_KEYBOARD_REPORT_SIZE];
    unsigned count, fail_at;
} recorder_t;

static bool record_edge(void *ctx, uint8_t report[MP_KEYBOARD_REPORT_SIZE])
{
    recorder_t *r = ctx;
    CHECK(r->count < MP_SEQUENCE_MAX_STEPS);
    if (r->count >= MP_SEQUENCE_MAX_STEPS) return false;
    memcpy(r->reports[r->count++], report, MP_KEYBOARD_REPORT_SIZE);
    return !r->fail_at || r->count != r->fail_at;
}

static const uint8_t shift_space[][MP_KEYBOARD_REPORT_SIZE] = {
    {2}, {2, 0, 0x2c}, {2}, {0}
};

static void check_phase(const mp_action_t *a, mp_key_gesture_t phase,
                        const uint8_t expected[][MP_KEYBOARD_REPORT_SIZE], unsigned n)
{
    recorder_t r = {0};
    CHECK(mp_keyboard_play(a, phase, record_edge, &r));
    CHECK(r.count == n && memcmp(expected, r.reports, n * MP_KEYBOARD_REPORT_SIZE) == 0);
    for (unsigned i = 1; i <= n; ++i) { /* A failed transfer must not execute any later edge. */
        r = (recorder_t){ .fail_at = i };
        CHECK(!mp_keyboard_play(a, phase, record_edge, &r) && r.count == i);
    }
}

static void check_gesture(const mp_action_t *a, const uint8_t expected[][MP_KEYBOARD_REPORT_SIZE],
                          unsigned pressed, unsigned total)
{
    /* Separate recorders catch early releases and presses replayed on lift. */
    check_phase(a, MP_KEY_HOLD_DOWN, expected, pressed);
    check_phase(a, MP_KEY_HOLD_UP, expected + pressed, total - pressed);
    if (a->kind != MP_ACTION_HOLD) check_phase(a, MP_KEY_CLICK, expected, total);
}

#define EDGE_PAGE "version: 1\nstart_page: a\npages:\n  - id: a\n    grid: {rows: 1, cols: 1}\n    keys:\n"
#define EDGE_ACTION EDGE_PAGE "      - {at: [0, 0], action: "

static void test_key_edges(void)
{
    const char *explicit_yaml = EDGE_PAGE "      - at: [0, 0]\n        action:\n          sequence:\n"
        "            - down: LEFT_SHIFT\n            - down: SPACE\n            - up: SPACEBAR\n            - up: LSHIFT\n";
    mp_config *cfg = parse_ok(explicit_yaml);
    if (!cfg) return;
    const mp_action_t copied = mp_config_page(cfg, 0)->keys[0].action;
    CHECK(copied.kind == MP_ACTION_SEQUENCE);
    char *saved = NULL;
    size_t bytes = 0;
    CHECK(mp_config_serialize(cfg, 80, &saved, &bytes) == ESP_OK);
    mp_config *reloaded = saved ? parse_ok(saved) : NULL;
    free(saved);
    const char *overlay = "version: 1\nstart_page: a\npages:\n  - id: b\n    grid: {rows: 1, cols: 1}\n    keys: []\n";
    mp_config *merged = NULL;
    CHECK(mp_config_parse_overlay(cfg, overlay, strlen(overlay), &merged, NULL) == ESP_OK);
    mp_config_free(cfg); /* Both overlay and queued copies must own their edges. */
    check_gesture(&copied, shift_space, 2, 4);
    if (reloaded) {
        const mp_action_t *restored = &mp_config_page(reloaded, 0)->keys[0].action;
        CHECK(restored->kind == MP_ACTION_SEQUENCE && restored->sequence.count == 4);
        check_gesture(restored, shift_space, 2, 4);
    }
    if (merged) check_gesture(&mp_config_page(merged, 0)->keys[0].action, shift_space, 2, 4);
    mp_config_free(merged);
    mp_config_free(reloaded);

    const mp_action_t chord = {.kind=MP_ACTION_TAP, .modifiers=2, .keys={0x2c}, .key_count=1};
    check_gesture(&chord, shift_space, 2, 4);
    const uint8_t space[][MP_KEYBOARD_REPORT_SIZE] = {{0,0,0x2c}, {0}};
    check_gesture(&(mp_action_t){.kind=MP_ACTION_TAP, .keys={0x2c}, .key_count=1}, space, 1, 2);
    const uint8_t only_mod[][MP_KEYBOARD_REPORT_SIZE] = {{0x20}, {0}};
    check_gesture(&(mp_action_t){.kind=MP_ACTION_TAP, .modifiers=0x20}, only_mod, 1, 2);
    const uint8_t multi[][MP_KEYBOARD_REPORT_SIZE] = {{3}, {3,0,4,5}, {3}, {0}};
    check_gesture(&(mp_action_t){.kind=MP_ACTION_TAP, .modifiers=3, .keys={4,5}, .key_count=2}, multi, 2, 4);
    mp_action_t hold = chord; hold.kind = MP_ACTION_HOLD;
    check_gesture(&hold, shift_space, 2, 4);

    cfg = parse_ok(EDGE_ACTION "{sequence: [{down: G}, {up: G}, {down: G}, {up: G}]}}\n");
    if (cfg) {
        const uint8_t gg[][MP_KEYBOARD_REPORT_SIZE] = {{0,0,0x0a}, {0}, {0,0,0x0a}, {0}};
        check_gesture(&mp_config_page(cfg, 0)->keys[0].action, gg, 3, 4);
        mp_config_free(cfg);
    }

    uint8_t full[MP_KEYBOARD_REPORT_SIZE] = {0};
    for (uint8_t u=4; u<10; ++u) CHECK(mp_keyboard_apply(full, (mp_key_edge_t){u,true}) == MP_EDGE_OK);
    CHECK(mp_keyboard_apply(full, (mp_key_edge_t){10,true}) == MP_EDGE_FULL);
    CHECK(mp_keyboard_apply(full, (mp_key_edge_t){0xe7,true}) == MP_EDGE_OK);
    CHECK(mp_keyboard_apply(full, (mp_key_edge_t){6,false}) == MP_EDGE_OK);
    CHECK(mp_keyboard_apply(full, (mp_key_edge_t){10,true}) == MP_EDGE_OK);
    CHECK(memcmp(full, (uint8_t[]){0x80,0,4,5,7,8,9,10}, sizeof(full)) == 0);

    cfg = parse_ok(EDGE_ACTION "{sequence: [{down: RIGHT_SHIFT}, {down: A}, {down: B}, {up: A}, "
                   "{up: RIGHT_SHIFT}, {down: A}, {up: B}, {up: A}]}}\n");
    if (cfg) {
        const uint8_t want[][MP_KEYBOARD_REPORT_SIZE] = {
            {32}, {32,0,4}, {32,0,4,5}, {32,0,5}, {0,0,5}, {0,0,5,4}, {0,0,4}, {0}
        };
        check_gesture(&mp_config_page(cfg,0)->keys[0].action, want, 6, 8);
        mp_config_free(cfg);
    }
    expect_error(EDGE_ACTION "{sequence: []}}\n", "1..");
    expect_error(EDGE_ACTION "{sequence: [{up: SPACE}]}}\n", "not down");
    expect_error(EDGE_ACTION "{sequence: [{down: LSHIFT}, {down: LEFT_SHIFT}]}}\n", "already down");
    expect_error(EDGE_ACTION "{sequence: [{down: SPACE}, {down: SPACEBAR}]}}\n", "already down");
    expect_error(EDGE_ACTION "{sequence: [{down: TAB}]}}\n", "release every");
    expect_error(EDGE_ACTION "{sequence: [{down: LSHIFT}]}}\n", "release every");
    expect_error(EDGE_ACTION "{sequence: [{down: A, up: A}]}}\n", "exactly one");
    expect_error(EDGE_ACTION "{sequence: [{typo: A}]}}\n", "exactly one");
    expect_error(EDGE_ACTION "{sequence: [{down: MUTE}]}}\n", "unknown or reserved");
    expect_error(EDGE_ACTION "{sequence: [{down: [A]}]}}\n", "scalar");
    expect_error(EDGE_ACTION "{tap: [A], sequence: []}}\n", "exactly one");
    expect_error(EDGE_ACTION "{sequence: [{down: A}, {down: B}, {down: C}, {down: D}, "
                 "{down: E}, {down: F}, {down: G}]}}\n", "more than 6");
    char limit[1024] = EDGE_ACTION "{sequence: [";
    for (unsigned i=0; i<MP_SEQUENCE_MAX_STEPS/2; ++i) strcat(limit, i ? ", {down: A}, {up: A}" : "{down: A}, {up: A}");
    size_t end = strlen(limit);
    strcpy(limit + end, "]}}\n");
    cfg = parse_ok(limit);
    if (cfg) {
        uint8_t repeated[MP_SEQUENCE_MAX_STEPS][MP_KEYBOARD_REPORT_SIZE] = {0};
        for (unsigned i = 0; i < MP_SEQUENCE_MAX_STEPS; i += 2) repeated[i][2] = 4;
        check_gesture(&mp_config_page(cfg, 0)->keys[0].action, repeated,
                      MP_SEQUENCE_MAX_STEPS - 1, MP_SEQUENCE_MAX_STEPS);
        mp_config_free(cfg);
    }
    strcpy(limit + end, ", {down: A}]}}\n");
    expect_error(limit, "1..");
}

/* Exercise the file we actually put on the card with the device parser and
 * HID usage table, not just a desktop YAML loader. */
static void test_software_pack(const char *path)
{
    FILE *f = fopen(path, "rb");
    CHECK(f != NULL);
    if (!f) return;
    char *data = malloc(MP_CONFIG_MAX_BYTES + 1);
    CHECK(data != NULL);
    if (!data) { fclose(f); return; }
    size_t n = fread(data, 1, MP_CONFIG_MAX_BYTES + 1, f);
    fclose(f);
    mp_config *cfg = NULL;
    mp_config_diag_t diag;
    CHECK(mp_config_parse(data, n, &cfg, &diag) == ESP_OK);
    free(data);
    if (!cfg) { printf("%s:%d: %s\n", diag.path, diag.line, diag.message); return; }
    CHECK(mp_config_page_count(cfg) == 38 && mp_config_button_count(cfg) == 375);
    for (uint16_t i = 0; i < mp_config_page_count(cfg); ++i) {
        const mp_page_t *p = mp_config_page(cfg, i);
        CHECK(p->rows == 2 && p->cols == 5 && p->key_count > 0 && p->key_count <= 10 && p->icon.mode == MP_ICON_IMAGE);
        for (uint16_t k = 0; k < p->key_count; ++k) {
            const mp_key_t *key = mp_page_key_at(p, p->keys[k].row, p->keys[k].col);
            if (!strcmp(p->id, "ad-route") && key && key->row == 0 && key->col == 4) {
                CHECK(key->action.kind == MP_ACTION_SEQUENCE);
                check_gesture(&key->action, shift_space, 2, 4);
            } else if (!strcmp(p->id, "vim-mode") && key && key->row == 0 && key->col == 3) {
                const uint8_t gi[][MP_KEYBOARD_REPORT_SIZE] = {{0,0,0x0a},{0},{2},{2,0,0x0c},{2},{0}};
                CHECK(key->action.kind == MP_ACTION_SEQUENCE);
                check_gesture(&key->action, gi, 4, 6);
            } else {
                CHECK(key && key->action.kind == MP_ACTION_TAP && key->action.key_count == 1);
            }
            if (!strcmp(p->id, "xl-data") && key && key->row == 0 && key->col == 4) {
                const uint8_t recalc[][MP_KEYBOARD_REPORT_SIZE] = {{5}, {5,0,0x42}, {5}, {0}};
                check_gesture(&key->action, recalc, 2, 4);
            }
            if (!strcmp(p->id, "vim-mode") && key && key->row == 1 && key->col == 4)
                CHECK(key->action.modifiers == 1 && key->action.keys[0] == 0x14); /* Ctrl+Q */
        }
    }
    /* Known HID usages/modifiers at one named slot in each application. */
    const struct { const char *page; uint8_t col, mods, usage; } sample[] = {
        {"ad-route", 0, 0x01, 0x1a}, {"sc-sketch", 0, 0, 0x0f}, {"ki-route", 0, 0, 0x1b},
        {"wd-font", 0, 0x01, 0x05}, {"pp-show", 1, 0x02, 0x3e}, {"xl-data", 0, 0x04, 0x2e},
        {"win-system", 0, 0x08, 0x08}, {"gnome-windows", 0, 0x08, 0x4b}, {"vim-mode", 0, 0, 0x29},
        {"ps-layers", 1, 0x01, 0x0d}, {"pr-edit", 0, 0x01, 0x0e}, {"pi-stage", 1, 0, 0x4b},
        {"ai-object", 0, 0x01, 0x09}, {"amd-record", 0, 0x03, 0x08}, {"nv-record", 0, 0x04, 0x42}
    };
    for (size_t i=0; i<sizeof(sample)/sizeof(*sample); ++i) {
        int n=mp_config_find_page(cfg,sample[i].page);
        const mp_key_t *k = n<0 ? NULL : mp_page_key_at(mp_config_page(cfg,n),0,sample[i].col);
        CHECK(k != NULL);
        if (k) {
            uint8_t report[MP_KEYBOARD_REPORT_SIZE]; mp_action_keyboard_report(&k->action,report);
            CHECK(report[0]==sample[i].mods && report[2]==sample[i].usage);
        }
    }
    mp_config_free(cfg);
}

static void test_drawer_config(void)
{
    mp_config *base=parse_ok(sample), *c=NULL, *round=NULL; mp_config_diag_t d;
    const mp_navigation_t *n=mp_config_navigation(base);
    CHECK(n && n->rows==2 && n->cols==4 && n->count==2 && n->targets==NULL);
    const char *prefix="version: 1\nstart_page: extra\npages:\n  - {id: extra, grid: {rows: 1, cols: 1}, keys: []}\nnavigation: ";
    char doc[512]; snprintf(doc,sizeof(doc),"%s{grid: {rows: 1, cols: 2}, pages: [extra, edit, tools]}\n",prefix);
    CHECK(mp_config_parse_overlay(base,doc,strlen(doc),&c,&d)==ESP_OK);
    if(c){n=mp_config_navigation(c);CHECK(n->rows==1 && n->cols==2 && n->count==3 && n->targets[0]==2 && n->targets[1]==0 && n->targets[2]==1);
        char *text=NULL;size_t len=0;CHECK(mp_config_serialize(c,75,&text,&len)==ESP_OK);CHECK(mp_config_parse(text,len,&round,&d)==ESP_OK);
        if(round) CHECK(mp_config_navigation(round)->targets[0]==2);free(text);mp_config_free(round);mp_config_free(c);}
    const char *invalid[]={"{grid: {rows: 0, cols: 1}}","{grid: {rows: 1, cols: 9}}","{grid: {rows: 2, cols: 2}, pages: []}",
        "{grid: {rows: 2, cols: 2}, pages: [extra, extra]}","{grid: {rows: 1, cols: 1}, pages: [missing]}","{grid: {rows: 1, cols: 2}, typo: 1}"};
    for(size_t i=0;i<sizeof(invalid)/sizeof(invalid[0]);i++){snprintf(doc,sizeof(doc),"%s%s\n",prefix,invalid[i]);CHECK(mp_config_parse_overlay(base,doc,strlen(doc),&c,&d)!=ESP_OK && !c && !strncmp(d.path,"navigation",10));}
    mp_config_free(base);
}

int main(int argc, char **argv)
{
    if (argc >= 2) test_builtin(argv[1], argc >= 4 ? argv[3] : NULL);
    if (argc >= 3) test_software_pack(argv[2]);
    test_drawer_config();
    test_sample();
    test_large_catalogue();
    test_block_style();
    test_comments_and_crlf();
    test_custom_pages();
    test_highlights();
    test_rotation_mapping();
    test_layout();
    test_errors();
    test_usage_names();
    test_key_edges();
    if (failures != 0) {
        printf("%d check(s) failed\n", failures);
        return 1;
    }
    printf("all config tests passed\n");
    return 0;
}
