#include <string.h>

#include "mp_profiles.h"

#include "profiles/landscape/pocket_profile.h"

void mp_profile_landscape(mp_profile_view_t *out)
{
    if (out == NULL) {
        return;
    }
    out->host_abi = pocket_profile.host_abi;
    out->tick_hz = pocket_profile.tick_hz;
    out->facts = pocket_profile.facts;
    memcpy(out->profile_hash, pocket_profile.profile_hash, sizeof(out->profile_hash));
}
