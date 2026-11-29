/* MIPI-DSI DPI picture for PocketJS: the BSP panel framebuffer plus the two
 * staging buffers the DPI display driver presents through the PPA. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "pocket/display_esp_dpi.h"
#include "pocket_drivers.h"
#include "mp_boot.h"
#include "mp_config.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Present the native first frame, then switch on the panel backlight. */
esp_err_t mp_display_start_boot(const mp_boot_view_t *first);
/* Called by the boot task until the guest takes over. */
esp_err_t mp_display_show_boot(const mp_boot_view_t *view);
/* Begin only with the old guest stopped; the new guest retains its own back
 * buffer while the animation presents. End joins the worker before handoff. */
esp_err_t mp_display_loading_begin(uint16_t rotation);
void mp_display_loading_end(void);
esp_err_t mp_display_show_reload_error(uint16_t rotation);

/* Logical picture size for a rotation: landscape for 90/270, portrait for
 * 0/180. The picture is presented turned onto the portrait panel for
 * landscape. */
void mp_display_logical_size(uint16_t rotation, uint32_t *width, uint32_t *height);

esp_err_t mp_display_create(uint16_t rotation, pocket_display_esp_dpi **out);

/* Called on the single guest runner. Keep its retained backing separate from
 * the two scanout buffers during the drawer; stop releases all borrowed state. */
bool mp_display_drawer_target(bool open, const mp_config *config, int page, int rotation);
void mp_display_drawer_sheet(int sheet);
void mp_display_drawer_press(int ordinal);
bool mp_display_drawer_settled(void);
void mp_display_drawer_reset(void);
void mp_display_end_frame(pocket_display_esp_dpi *display, int32_t status);

esp_err_t mp_display_snapshot(uint16_t *pixels, size_t bytes, uint16_t *rotation);

/* Bytes both staging buffers of the created display reserve. */
size_t mp_display_frame_buffer_bytes(void);

#ifdef __cplusplus
}
#endif
