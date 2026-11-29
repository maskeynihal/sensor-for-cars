#pragma once
#include "freertos/FreeRTOS.h"
#include "sim.h"

typedef void *TaskHandle_t;
typedef void (*TaskFunction_t)(void *);
#define tskNO_AFFINITY 0x7FFFFFFF

// Records the request (sim::tasksCreated, sim::lastTaskCore); never runs the task.
inline BaseType_t xTaskCreatePinnedToCore(TaskFunction_t, const char *, uint32_t stackBytes, void *, UBaseType_t,
                                          TaskHandle_t *handle, BaseType_t core) {
  sim::tasksCreated++;
  sim::lastTaskCore = (int)core;
  sim::lastTaskStack = stackBytes;
  static int dummy;
  if (handle) *handle = &dummy;
  return pdPASS;
}
void vTaskDelay(TickType_t ticks);  // advances fake time, like delay()
