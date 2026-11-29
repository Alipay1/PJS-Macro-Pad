#pragma once
typedef struct {
    int unused;
} StaticSemaphore_t;
typedef StaticSemaphore_t *SemaphoreHandle_t;
SemaphoreHandle_t xSemaphoreCreateMutexStatic(StaticSemaphore_t *storage);
int xSemaphoreTake(SemaphoreHandle_t semaphore, unsigned long ticks);
int xSemaphoreGive(SemaphoreHandle_t semaphore);
