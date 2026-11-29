#pragma once
#include <stdint.h>
#include "esp_err.h"
enum {MP_SD};
typedef struct { esp_err_t error; int32_t value,detail; uint32_t ticket; } mp_board_event_t;
static inline void mp_bus_report(int id, esp_err_t err, int value, int detail) { }
static inline void mp_bus_send(int id, mp_board_event_t event) { }
