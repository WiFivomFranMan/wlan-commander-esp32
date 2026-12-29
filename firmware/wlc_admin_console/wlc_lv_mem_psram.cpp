/*
 * WLAN Commander Admin & Console Sensor Firmware
 * Copyright (c) 2026 Kevin Franzen / WLAN Geeks LLC
 * SPDX-License-Identifier: MIT
 *
 * Written by slientnight (github.com/slientnight/wlan-commander-esp32, MIT).
 *
 * LVGL memory hooks for the touchscreen builds (LV_USE_STDLIB_MALLOC =
 * LV_STDLIB_CUSTOM). Every LVGL object, style and draw buffer goes to PSRAM,
 * so the screen does not use up the internal RAM that Bluetooth, Wi-Fi, USB
 * and SSH need. Falls back to internal RAM only if PSRAM is full.
 */

#include "src/boards/wlc_board_pins.h"

#if WLC_HAS_SCREEN

#include <esp_heap_caps.h>
#include <lvgl.h>

extern "C" {

void lv_mem_init(void) {}

void lv_mem_deinit(void) {}

lv_mem_pool_t lv_mem_add_pool(void* mem, size_t bytes) {
  LV_UNUSED(mem);
  LV_UNUSED(bytes);
  return NULL;
}

void lv_mem_remove_pool(lv_mem_pool_t pool) { LV_UNUSED(pool); }

void* lv_malloc_core(size_t size) {
  void* p = heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  return p ? p : heap_caps_malloc(size, MALLOC_CAP_8BIT);
}

void* lv_realloc_core(void* p, size_t new_size) {
  void* q = heap_caps_realloc(p, new_size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  return q ? q : heap_caps_realloc(p, new_size, MALLOC_CAP_8BIT);
}

void lv_free_core(void* p) { heap_caps_free(p); }

void lv_mem_monitor_core(lv_mem_monitor_t* mon_p) { LV_UNUSED(mon_p); }

lv_result_t lv_mem_test_core(void) { return LV_RESULT_OK; }

}  // extern "C"

#endif
