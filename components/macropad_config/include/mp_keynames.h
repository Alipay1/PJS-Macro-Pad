/* HID usage name tables for the keyboard (0x07) and consumer (0x0C) pages. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const char *name;
    uint16_t usage;
} mp_usage_name_t;

/* TRUE when the keyboard usage is defined and pressable in HID Usage Tables
 * 1.7 chapter 10: 0x04..0xA4, the keypad block 0xB0..0xDD and the eight
 * modifiers 0xE0..0xE7. 0x00..0x03 (reserved, error rollover, POST fail,
 * error undefined) and 0xA5..0xAF are rejected. */
bool mp_usage_is_key(uint16_t usage);
bool mp_usage_is_modifier(uint16_t usage);

/* Looks up a keyboard usage by name (case insensitive) or by the kbd:0xNN
 * form. Returns FALSE when unknown. */
bool mp_usage_from_key_name(const char *name, uint16_t *usage);

/* Reverse lookup used by the UI legend and the tests; returns a static name
 * or NULL. */
const char *mp_usage_key_name(uint16_t usage);

/* Consumer page names. */
bool mp_usage_from_consumer_name(const char *name, uint16_t *usage);
const char *mp_usage_consumer_name(uint16_t usage);

/* Modifier bit for a keyboard usage (0xE0..0xE7 -> bit 0..7), or 0 when the
 * usage is not a modifier. */
uint8_t mp_usage_modifier_bit(uint16_t usage);

#ifdef __cplusplus
}
#endif
