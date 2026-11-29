#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#endif

static inline void *mp_malloc(size_t size)
{
#ifdef ESP_PLATFORM
    void *memory = heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (memory == NULL) {
        memory = heap_caps_malloc(size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    }
    return memory;
#else
    return malloc(size);
#endif
}

static inline void *mp_calloc(size_t count, size_t size)
{
    if (size != 0 && count > SIZE_MAX / size) {
        return NULL;
    }
    void *memory = mp_malloc(count * size);
    if (memory != NULL) {
        memset(memory, 0, count * size);
    }
    return memory;
}

static inline void *mp_realloc(void *memory, size_t size)
{
#ifdef ESP_PLATFORM
    return heap_caps_realloc(memory, size, MALLOC_CAP_8BIT);
#else
    return realloc(memory, size);
#endif
}
