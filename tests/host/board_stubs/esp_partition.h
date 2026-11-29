#pragma once
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
typedef uint8_t esp_partition_subtype_t;
#define ESP_PARTITION_TYPE_DATA 1
typedef struct { size_t size; uint8_t *bytes; } esp_partition_t;
const esp_partition_t *esp_partition_find_first(int, esp_partition_subtype_t, const char *);
esp_err_t esp_partition_read(const esp_partition_t *,size_t,void *,size_t);
esp_err_t esp_partition_write(const esp_partition_t *,size_t,const void *,size_t);
esp_err_t esp_partition_erase_range(const esp_partition_t *,size_t,size_t);
