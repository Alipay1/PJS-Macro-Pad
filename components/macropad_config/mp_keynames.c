#include "mp_keynames.h"

#include <ctype.h>
#include <string.h>

static const mp_usage_name_t kbd_names[] = {
    {"A", 0x04}, {"B", 0x05}, {"C", 0x06}, {"D", 0x07}, {"E", 0x08}, {"F", 0x09},
    {"G", 0x0A}, {"H", 0x0B}, {"I", 0x0C}, {"J", 0x0D}, {"K", 0x0E}, {"L", 0x0F},
    {"M", 0x10}, {"N", 0x11}, {"O", 0x12}, {"P", 0x13}, {"Q", 0x14}, {"R", 0x15},
    {"S", 0x16}, {"T", 0x17}, {"U", 0x18}, {"V", 0x19}, {"W", 0x1A}, {"X", 0x1B},
    {"Y", 0x1C}, {"Z", 0x1D},
    {"1", 0x1E}, {"2", 0x1F}, {"3", 0x20}, {"4", 0x21}, {"5", 0x22},
    {"6", 0x23}, {"7", 0x24}, {"8", 0x25}, {"9", 0x26}, {"0", 0x27},
    {"ENTER", 0x28}, {"RETURN", 0x28},
    {"ESCAPE", 0x29}, {"BACKSPACE", 0x2A}, {"TAB", 0x2B},
    {"SPACEBAR", 0x2C}, {"SPACE", 0x2C},
    {"MINUS", 0x2D}, {"EQUAL", 0x2E}, {"LEFTBRACE", 0x2F}, {"RIGHTBRACE", 0x30},
    {"BACKSLASH", 0x31}, {"NONUS_HASH", 0x32}, {"SEMICOLON", 0x33},
    {"APOSTROPHE", 0x34}, {"GRAVE", 0x35}, {"COMMA", 0x36}, {"DOT", 0x37},
    {"SLASH", 0x38}, {"CAPSLOCK", 0x39},
    {"F1", 0x3A}, {"F2", 0x3B}, {"F3", 0x3C}, {"F4", 0x3D}, {"F5", 0x3E},
    {"F6", 0x3F}, {"F7", 0x40}, {"F8", 0x41}, {"F9", 0x42}, {"F10", 0x43},
    {"F11", 0x44}, {"F12", 0x45},
    {"PRINTSCREEN", 0x46}, {"SCROLLLOCK", 0x47}, {"PAUSE", 0x48},
    {"INSERT", 0x49}, {"HOME", 0x4A}, {"PAGEUP", 0x4B}, {"DELETE", 0x4C},
    {"END", 0x4D}, {"PAGEDOWN", 0x4E},
    {"RIGHT", 0x4F}, {"LEFT", 0x50}, {"DOWN", 0x51}, {"UP", 0x52},
    {"NUMLOCK", 0x53}, {"KP_SLASH", 0x54}, {"KP_ASTERISK", 0x55},
    {"KP_MINUS", 0x56}, {"KP_PLUS", 0x57}, {"KP_ENTER", 0x58},
    {"KP_1", 0x59}, {"KP_2", 0x5A}, {"KP_3", 0x5B}, {"KP_4", 0x5C},
    {"KP_5", 0x5D}, {"KP_6", 0x5E}, {"KP_7", 0x5F}, {"KP_8", 0x60},
    {"KP_9", 0x61}, {"KP_0", 0x62}, {"KP_DOT", 0x63},
    {"NONUS_BACKSLASH", 0x64}, {"APPLICATION", 0x65}, {"POWER", 0x66},
    {"KP_EQUAL", 0x67},
    {"F13", 0x68}, {"F14", 0x69}, {"F15", 0x6A}, {"F16", 0x6B}, {"F17", 0x6C},
    {"F18", 0x6D}, {"F19", 0x6E}, {"F20", 0x6F}, {"F21", 0x70}, {"F22", 0x71},
    {"F23", 0x72}, {"F24", 0x73},
    {"EXECUTE", 0x74}, {"HELP", 0x75}, {"MENU", 0x76}, {"SELECT", 0x77},
    {"STOP", 0x78}, {"AGAIN", 0x79}, {"UNDO", 0x7A}, {"CUT", 0x7B},
    {"COPY", 0x7C}, {"PASTE", 0x7D}, {"FIND", 0x7E}, {"MUTE_KBD", 0x7F},
    {"VOLUMEUP", 0x80}, {"VOLUMEDOWN", 0x81},
    {"LOCKINGCAPSLOCK", 0x82}, {"LOCKINGNUMLOCK", 0x83}, {"LOCKINGSCROLLLOCK", 0x84},
    {"KP_COMMA", 0x85}, {"KP_EQUAL_AS400", 0x86},
    {"INTERNATIONAL1", 0x87}, {"INTERNATIONAL2", 0x88}, {"INTERNATIONAL3", 0x89},
    {"INTERNATIONAL4", 0x8A}, {"INTERNATIONAL5", 0x8B}, {"INTERNATIONAL6", 0x8C},
    {"INTERNATIONAL7", 0x8D}, {"INTERNATIONAL8", 0x8E}, {"INTERNATIONAL9", 0x8F},
    {"LANG1", 0x90}, {"LANG2", 0x91}, {"LANG3", 0x92}, {"LANG4", 0x93},
    {"LANG5", 0x94}, {"LANG6", 0x95}, {"LANG7", 0x96}, {"LANG8", 0x97},
    {"LANG9", 0x98},
    {"ALTERNATE_ERASE", 0x99}, {"SYSREQ_ATTENTION", 0x9A}, {"CANCEL", 0x9B},
    {"CLEAR", 0x9C}, {"PRIOR", 0x9D}, {"RETURN2", 0x9E}, {"SEPARATOR", 0x9F},
    {"OUT", 0xA0}, {"OPER", 0xA1}, {"CLEAR_AGAIN", 0xA2}, {"CRSEL_PROPS", 0xA3},
    {"EXSEL", 0xA4},
    {"KP_00", 0xB0}, {"KP_000", 0xB1}, {"THOUSANDS_SEPARATOR", 0xB2},
    {"DECIMAL_SEPARATOR", 0xB3}, {"CURRENCY_UNIT", 0xB4}, {"CURRENCY_SUBUNIT", 0xB5},
    {"KP_LEFT_PARENTHESIS", 0xB6}, {"KP_RIGHT_PARENTHESIS", 0xB7},
    {"KP_LEFT_BRACE", 0xB8}, {"KP_RIGHT_BRACE", 0xB9}, {"KP_TAB", 0xBA},
    {"KP_BACKSPACE", 0xBB}, {"KP_A", 0xBC}, {"KP_B", 0xBD}, {"KP_C", 0xBE},
    {"KP_D", 0xBF}, {"KP_E", 0xC0}, {"KP_F", 0xC1}, {"KP_XOR", 0xC2},
    {"KP_CARET", 0xC3}, {"KP_PERCENT", 0xC4}, {"KP_LESS", 0xC5},
    {"KP_GREATER", 0xC6}, {"KP_AMPERSAND", 0xC7}, {"KP_DOUBLE_AMPERSAND", 0xC8},
    {"KP_VERTICAL_BAR", 0xC9}, {"KP_DOUBLE_VERTICAL_BAR", 0xCA},
    {"KP_COLON", 0xCB}, {"KP_HASH", 0xCC}, {"KP_SPACE", 0xCD}, {"KP_AT", 0xCE},
    {"KP_EXCLAMATION", 0xCF}, {"KP_MEMORY_STORE", 0xD0},
    {"KP_MEMORY_RECALL", 0xD1}, {"KP_MEMORY_CLEAR", 0xD2},
    {"KP_MEMORY_ADD", 0xD3}, {"KP_MEMORY_SUBTRACT", 0xD4},
    {"KP_MEMORY_MULTIPLY", 0xD5}, {"KP_MEMORY_DIVIDE", 0xD6},
    {"KP_PLUS_MINUS", 0xD7}, {"KP_CLEAR", 0xD8}, {"KP_CLEAR_ENTRY", 0xD9},
    {"KP_BINARY", 0xDA}, {"KP_OCTAL", 0xDB}, {"KP_DECIMAL", 0xDC},
    {"KP_HEXADECIMAL", 0xDD},
    {"LEFT_CTRL", 0xE0}, {"LEFT_SHIFT", 0xE1}, {"LEFT_ALT", 0xE2},
    {"LEFT_GUI", 0xE3}, {"RIGHT_CTRL", 0xE4}, {"RIGHT_SHIFT", 0xE5},
    {"RIGHT_ALT", 0xE6}, {"RIGHT_GUI", 0xE7},
    {"LCTRL", 0xE0}, {"LSHIFT", 0xE1}, {"LALT", 0xE2}, {"LGUI", 0xE3},
    {"RCTRL", 0xE4}, {"RSHIFT", 0xE5}, {"RALT", 0xE6}, {"RGUI", 0xE7},
};

static const mp_usage_name_t consumer_names[] = {
    {"MUTE", 0x00E2},
    {"VOLUME_UP", 0x00E9},
    {"VOLUME_DOWN", 0x00EA},
    {"PLAY_PAUSE", 0x00CD},
    {"PLAY", 0x00B0},
    {"PAUSE", 0x00B1},
    {"RECORD", 0x00B2},
    {"FAST_FORWARD", 0x00B3},
    {"REWIND", 0x00B4},
    {"NEXT_TRACK", 0x00B5},
    {"PREV_TRACK", 0x00B6},
    {"STOP_TRACK", 0x00B7},
    {"EJECT", 0x00B8},
    {"BRIGHTNESS_UP", 0x006F},
    {"BRIGHTNESS_DOWN", 0x0070},
};

bool mp_usage_is_key(uint16_t usage)
{
    if (usage >= 0x04 && usage <= 0xA4) {
        return true;
    }
    if (usage >= 0xB0 && usage <= 0xDD) {
        return true;
    }
    return usage >= 0xE0 && usage <= 0xE7;
}

bool mp_usage_is_modifier(uint16_t usage)
{
    return usage >= 0xE0 && usage <= 0xE7;
}

uint8_t mp_usage_modifier_bit(uint16_t usage)
{
    if (!mp_usage_is_modifier(usage)) {
        return 0;
    }
    return (uint8_t)(1u << (usage - 0xE0));
}

static bool names_equal(const char *a, const char *b)
{
    while (*a != '\0' && *b != '\0') {
        unsigned char ca = (unsigned char)*a++;
        unsigned char cb = (unsigned char)*b++;
        if (tolower(ca) != tolower(cb)) {
            return false;
        }
    }
    return *a == '\0' && *b == '\0';
}

static bool parse_hex_usage(const char *text, uint16_t *usage)
{
    if (strncmp(text, "kbd:0x", 6) != 0 && strncmp(text, "KBD:0x", 6) != 0) {
        return false;
    }
    text += 6;
    if (*text == '\0') {
        return false;
    }
    uint32_t value = 0;
    int digits = 0;
    while (*text != '\0') {
        char c = *text++;
        int digit;
        if (c >= '0' && c <= '9') {
            digit = c - '0';
        } else if (c >= 'a' && c <= 'f') {
            digit = c - 'a' + 10;
        } else if (c >= 'A' && c <= 'F') {
            digit = c - 'A' + 10;
        } else {
            return false;
        }
        value = (value << 4) | (uint32_t)digit;
        if (++digits > 2) {
            return false;
        }
    }
    *usage = (uint16_t)value;
    return true;
}

bool mp_usage_from_key_name(const char *name, uint16_t *usage)
{
    if (name == NULL || usage == NULL) {
        return false;
    }
    if (parse_hex_usage(name, usage)) {
        return mp_usage_is_key(*usage);
    }
    for (size_t i = 0; i < sizeof(kbd_names) / sizeof(kbd_names[0]); i++) {
        if (names_equal(kbd_names[i].name, name)) {
            *usage = kbd_names[i].usage;
            return true;
        }
    }
    return false;
}

const char *mp_usage_key_name(uint16_t usage)
{
    for (size_t i = 0; i < sizeof(kbd_names) / sizeof(kbd_names[0]); i++) {
        if (kbd_names[i].usage == usage) {
            return kbd_names[i].name;
        }
    }
    return NULL;
}

bool mp_usage_from_consumer_name(const char *name, uint16_t *usage)
{
    if (name == NULL || usage == NULL) {
        return false;
    }
    for (size_t i = 0; i < sizeof(consumer_names) / sizeof(consumer_names[0]); i++) {
        if (names_equal(consumer_names[i].name, name)) {
            *usage = consumer_names[i].usage;
            return true;
        }
    }
    return false;
}

const char *mp_usage_consumer_name(uint16_t usage)
{
    for (size_t i = 0; i < sizeof(consumer_names) / sizeof(consumer_names[0]); i++) {
        if (consumer_names[i].usage == usage) {
            return consumer_names[i].name;
        }
    }
    return NULL;
}
