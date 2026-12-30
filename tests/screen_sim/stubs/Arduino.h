// Just enough of the board to run the touch screen code on a computer, with a clock of its own.
#pragma once
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
extern uint32_t g_sim_ms;
inline uint32_t millis() { return g_sim_ms; }
inline void delay(uint32_t ms) { g_sim_ms += ms; }
struct SimSerial { void print(const char*) {} };
inline SimSerial Serial;
enum { ESP_RST_POWERON = 1, ESP_RST_EXT, ESP_RST_SW, ESP_RST_PANIC, ESP_RST_INT_WDT, ESP_RST_TASK_WDT, ESP_RST_WDT, ESP_RST_DEEPSLEEP, ESP_RST_BROWNOUT, ESP_RST_USB };
inline int esp_reset_reason() { return ESP_RST_POWERON; }
enum { MALLOC_CAP_DMA = 1, MALLOC_CAP_INTERNAL = 2, MALLOC_CAP_SPIRAM = 4, MALLOC_CAP_8BIT = 8 };
inline void* heap_caps_malloc(size_t n, int) { return malloc(n); }
inline void* heap_caps_calloc(size_t n, size_t s, int) { return calloc(n, s); }
inline size_t heap_caps_get_free_size(int) { return 80000; }
inline size_t heap_caps_get_largest_free_block(int) { return 30000; }
typedef int BaseType_t;
enum { pdPASS = 1 };
// A task runs at once, or later when a check wants to do something in between.
struct SimTask { bool later = false; void (*fn)(void*) = nullptr; void* arg = nullptr; };
inline SimTask g_sim_task;
inline int xTaskCreate(void (*fn)(void*), const char*, int, void* arg, int, void*) {
  if (g_sim_task.later) { g_sim_task.fn = fn; g_sim_task.arg = arg; } else fn(arg);
  return pdPASS;
}
inline void vTaskDelete(void*) {}
