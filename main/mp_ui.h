/* Lifecycle of the PocketJS guest that paints every page: panel, runtime, QuickJS guest and the runner task. */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "mp_config.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Creates the panel for the rotation and boots the matching (portrait or landscape) bundle on its own task. */
esp_err_t mp_ui_start(uint16_t rotation, const mp_config *deck);
/* Stops the runner and frees the guest but retains board-owned display staging. False if the runner did not stop; the UI is then left alone. */
bool mp_ui_stop(void);
/* Rotation the running UI was started with. */
uint16_t mp_ui_rotation(void);
/* Logs frame and error counts from the runner, if one is running. */
void mp_ui_log_stats(void);

#ifdef __cplusplus
}
#endif
