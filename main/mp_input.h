/* Single-contact touch source. Panel coordinates become logical picture
 * coordinates with the rotation mapping from mp_layout.h before the runtime
 * sees them; the driver never reports a contact it cannot place. */
#pragma once

#include <stdint.h>
#include "esp_err.h"
#include "pocket_drivers.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t mp_input_subscribe(void);
void mp_input_set_rotation(uint16_t rotation);
const pocket_input_source_v1 *mp_input_vtable(void);

#ifdef __cplusplus
}
#endif
