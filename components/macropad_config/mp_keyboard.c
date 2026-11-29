#include "mp_keyboard.h"

#include <string.h>
#include "mp_keynames.h"

mp_edge_result_t mp_keyboard_apply(uint8_t report[MP_KEYBOARD_REPORT_SIZE], mp_key_edge_t edge)
{
    uint8_t bit = mp_usage_modifier_bit(edge.usage);
    if (bit) {
        if (edge.down == ((report[0] & bit) != 0))
            return edge.down ? MP_EDGE_ALREADY_DOWN : MP_EDGE_NOT_DOWN;
        report[0] ^= bit;
        return MP_EDGE_OK;
    }
    uint8_t *keys = report + 2;
    size_t i = 0;
    while (i < MP_KEYBOARD_KEYS && keys[i] && keys[i] != edge.usage) ++i;
    if (i < MP_KEYBOARD_KEYS && keys[i] == edge.usage) {
        if (edge.down) return MP_EDGE_ALREADY_DOWN;
        memmove(keys + i, keys + i + 1, MP_KEYBOARD_KEYS - i - 1);
        keys[MP_KEYBOARD_KEYS - 1] = 0;
    } else {
        if (!edge.down) return MP_EDGE_NOT_DOWN;
        if (i == MP_KEYBOARD_KEYS) return MP_EDGE_FULL;
        keys[i] = edge.usage;
    }
    return MP_EDGE_OK;
}

bool mp_keyboard_play(const mp_action_t *action, mp_key_gesture_t gesture,
                      mp_keyboard_emit_t emit, void *ctx)
{
    uint8_t state[MP_KEYBOARD_REPORT_SIZE] = {0};
    if (!action || !emit) return false;
    if (action->kind == MP_ACTION_SEQUENCE) {
        if (gesture != MP_KEY_CLICK || !action->sequence.count || action->sequence.count > MP_SEQUENCE_MAX_STEPS)
            return false;
        for (unsigned i = 0; i < action->sequence.count; ++i) {
            if (mp_keyboard_apply(state, action->sequence.steps[i]) != MP_EDGE_OK ||
                !emit(ctx, state)) return false;
        }
        return !state[0] && !state[2]; /* Never report success with a key held. */
    }

    if ((gesture == MP_KEY_CLICK && action->kind != MP_ACTION_TAP) ||
        (gesture != MP_KEY_CLICK && action->kind != MP_ACTION_HOLD) || action->key_count > MP_KEYBOARD_KEYS)
        return false;
    const bool split = action->modifiers && action->key_count;
    if (gesture != MP_KEY_HOLD_UP) {
        state[0] = action->modifiers;
        if (split && !emit(ctx, state)) return false;
        mp_action_keyboard_report(action, state);
        if (!emit(ctx, state)) return false;
    }
    if (gesture != MP_KEY_HOLD_DOWN) {
        memset(state, 0, sizeof(state));
        if (split) {
            state[0] = action->modifiers;
            if (!emit(ctx, state)) return false;
            state[0] = 0;
        }
        if (!emit(ctx, state)) return false;
    }
    return true;
}
