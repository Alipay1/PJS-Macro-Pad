/* Values from the two exported PocketJS host profiles. Each profile's
 * generated header is compiled in its own translation unit because both use
 * the same `pocket_profile.h` names. */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "pocket_runtime.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint32_t host_abi;
    uint32_t tick_hz;
    const pocket_profile_facts *facts;
    uint8_t profile_hash[32];
} mp_profile_view_t;

void mp_profile_landscape(mp_profile_view_t *out);
void mp_profile_portrait(mp_profile_view_t *out);

#ifdef __cplusplus
}
#endif
