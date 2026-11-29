#pragma once
#include "freertos/FreeRTOS.h"

// Host mutex: single-threaded, so take always succeeds.
typedef void *SemaphoreHandle_t;
inline SemaphoreHandle_t xSemaphoreCreateMutex() { static int m; return &m; }
inline BaseType_t xSemaphoreTake(SemaphoreHandle_t m, TickType_t) { return m ? pdTRUE : pdFALSE; }
inline BaseType_t xSemaphoreGive(SemaphoreHandle_t m) { return m ? pdTRUE : pdFALSE; }
