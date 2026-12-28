/*
 * WLAN Commander Admin & Console Sensor Firmware
 * Copyright (c) 2026 Kevin Franzen / WLAN Geeks LLC
 * SPDX-License-Identifier: MIT
 */

#include "wlc_ui.h"
#include "wlc_usb_s3.h"

#if WLC_HAS_UI

#include <Arduino.h>
#include <LovyanGFX.hpp>
#include <Wire.h>
#include <lvgl.h>

#include <cstdarg>
#include <cstdio>
#include <string>

// Pins from docs/es3c28p-hardware.md (LCDWiki ES3C28P page). Not yet checked
// against the schematic or a real board.
namespace {


// Debug lines go to UART0 and, when active, the USB CDC port. Boot-time
// probe results are also kept and repeated every 5 s, because the USB port
// re-enumerates on reset and a terminal usually misses the first lines.
std::string g_boot_summary;

void ui_log(bool keep, const char* fmt, ...) {
  char buf[160];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);
  Serial.print(buf);
  wlc::usb_cdc_log(buf);
  if (keep) g_boot_summary += buf;
}

constexpr int kScreenW = 240;
constexpr int kScreenH = 320;
constexpr int kBatteryAdcGpio = 9;  // battery voltage input

class Display : public lgfx::LGFX_Device {
  lgfx::Panel_ILI9341 panel_;
  lgfx::Bus_SPI bus_;
  lgfx::Light_PWM light_;
  lgfx::Touch_FT5x06 touch_;  // FT6336G is register compatible

 public:
  Display() {
    {
      auto cfg = bus_.config();
      cfg.spi_host = SPI3_HOST;
      cfg.spi_mode = 0;
      cfg.freq_write = 40000000;
      cfg.freq_read = 16000000;
      cfg.spi_3wire = false;
      cfg.use_lock = true;
      cfg.dma_channel = SPI_DMA_CH_AUTO;
      cfg.pin_sclk = 12;
      cfg.pin_mosi = 11;
      cfg.pin_miso = 13;
      cfg.pin_dc = 46;
      bus_.config(cfg);
      panel_.setBus(&bus_);
    }
    {
      auto cfg = panel_.config();
      cfg.pin_cs = 10;
      cfg.pin_rst = -1;  // shared with chip EN
      cfg.pin_busy = -1;
      cfg.panel_width = kScreenW;
      cfg.panel_height = kScreenH;
      cfg.offset_x = 0;
      cfg.offset_y = 0;
      cfg.readable = false;
      cfg.invert = true;  // [unverified] IPS ILI9341 panels usually need this
      cfg.rgb_order = false;
      cfg.dlen_16bit = false;
      cfg.bus_shared = false;
      panel_.config(cfg);
    }
    {
      auto cfg = light_.config();
      cfg.pin_bl = 45;
      cfg.invert = false;
      cfg.freq = 44100;
      cfg.pwm_channel = 7;
      light_.config(cfg);
      panel_.setLight(&light_);
    }
    {
      auto cfg = touch_.config();
      cfg.x_min = 0;
      cfg.x_max = kScreenW - 1;
      cfg.y_min = 0;
      cfg.y_max = kScreenH - 1;
      cfg.pin_int = 17;
      cfg.pin_rst = 18;
      cfg.bus_shared = false;
      cfg.offset_rotation = 0;
      cfg.i2c_port = 0;
      cfg.i2c_addr = 0x38;
      cfg.pin_sda = 16;
      cfg.pin_scl = 15;
      cfg.freq = 400000;
      touch_.config(cfg);
      panel_.setTouch(&touch_);
    }
    setPanel(&panel_);
  }
};

Display g_lcd;
lv_display_t* g_disp = nullptr;
lv_obj_t* g_tabs = nullptr;
lv_obj_t* g_host_lbl = nullptr;
lv_obj_t* g_batt_lbl = nullptr;
lv_obj_t* g_home_lbl = nullptr;
lv_obj_t* g_ports_lbl = nullptr;
lv_obj_t* g_conn_lbl = nullptr;
lv_obj_t* g_more_lbl = nullptr;

constexpr size_t kBufLines = 40;
alignas(4) uint8_t* g_buf1 = nullptr;
alignas(4) uint8_t* g_buf2 = nullptr;

void flush_cb(lv_display_t* disp, const lv_area_t* area, uint8_t* px_map) {
  const int32_t w = area->x2 - area->x1 + 1;
  const int32_t h = area->y2 - area->y1 + 1;
  g_lcd.startWrite();
  g_lcd.setAddrWindow(area->x1, area->y1, w, h);
  // LVGL 9 RGB565 is native 16-bit on this CPU, so use rgb565_t (not swap565_t).
  g_lcd.writePixels(reinterpret_cast<lgfx::rgb565_t*>(px_map), w * h);
  g_lcd.endWrite();
  lv_display_flush_ready(disp);
}

void touch_cb(lv_indev_t*, lv_indev_data_t* data) {
  int32_t x = 0, y = 0;
  if (g_lcd.getTouch(&x, &y)) {
    static uint32_t last_log = 0;
    if (millis() - last_log > 250) {
      last_log = millis();
      ui_log(false, "ui: touch x=%ld y=%ld\n", (long)x, (long)y);
    }
    data->state = LV_INDEV_STATE_PRESSED;
    data->point.x = x;
    data->point.y = y;
  } else {
    data->state = LV_INDEV_STATE_RELEASED;
  }
}

uint32_t tick_cb() { return millis(); }

lv_obj_t* make_label(lv_obj_t* parent, const char* text) {
  lv_obj_t* l = lv_label_create(parent);
  lv_label_set_text(l, text);
  lv_obj_set_width(l, lv_pct(100));
  lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
  return l;
}

void build_ui() {
  lv_obj_t* scr = lv_screen_active();
  lv_obj_set_style_bg_color(scr, lv_color_hex(0x101418), 0);
  lv_obj_set_style_text_color(scr, lv_color_hex(0xE6EDF3), 0);

  // Status bar (24 px)
  lv_obj_t* bar = lv_obj_create(scr);
  lv_obj_set_size(bar, kScreenW, 24);
  lv_obj_set_pos(bar, 0, 0);
  lv_obj_set_style_radius(bar, 0, 0);
  lv_obj_set_style_border_width(bar, 0, 0);
  lv_obj_set_style_pad_all(bar, 2, 0);
  lv_obj_set_style_bg_color(bar, lv_color_hex(0x1B2330), 0);
  lv_obj_remove_flag(bar, LV_OBJ_FLAG_SCROLLABLE);
  g_host_lbl = lv_label_create(bar);
  lv_label_set_text(g_host_lbl, "wlc");
  lv_obj_align(g_host_lbl, LV_ALIGN_LEFT_MID, 2, 0);
  g_batt_lbl = lv_label_create(bar);
  lv_label_set_text(g_batt_lbl, "");
  lv_obj_align(g_batt_lbl, LV_ALIGN_RIGHT_MID, -2, 0);

  // Bottom tab bar (56 px) with four tabs
  g_tabs = lv_tabview_create(scr);
  lv_obj_set_size(g_tabs, kScreenW, kScreenH - 24);
  lv_obj_set_pos(g_tabs, 0, 24);
  lv_tabview_set_tab_bar_position(g_tabs, LV_DIR_BOTTOM);
  lv_tabview_set_tab_bar_size(g_tabs, 56);
  lv_obj_set_style_bg_color(g_tabs, lv_color_hex(0x101418), 0);

  lv_obj_t* home = lv_tabview_add_tab(g_tabs, "Home");
  lv_obj_t* ports = lv_tabview_add_tab(g_tabs, "Ports");
  lv_obj_t* conn = lv_tabview_add_tab(g_tabs, "Conn");
  lv_obj_t* more = lv_tabview_add_tab(g_tabs, "More");
  g_home_lbl = make_label(home, "starting");
  g_ports_lbl = make_label(ports, "no ports");
  g_conn_lbl = make_label(conn, "");
  g_more_lbl = make_label(more, "Settings, security and log screens are not built yet.");
}

}  // namespace

namespace wlc {
namespace ui {

// Debug aid: release the touch controller from reset and list I2C devices on
// the touch bus. FT6336G should answer at 0x38.
static void touch_i2c_probe() {
  pinMode(18, OUTPUT);
  digitalWrite(18, LOW);
  delay(10);
  digitalWrite(18, HIGH);
  delay(100);
  pinMode(17, INPUT_PULLUP);
  Wire.begin(16, 15, 100000);
  int found = 0;
  for (uint8_t a = 0x08; a < 0x78; a++) {
    Wire.beginTransmission(a);
    if (Wire.endTransmission() == 0) {
      ui_log(true, "ui: i2c device at 0x%02X\n", a);
      found++;
    }
  }
  if (!found) ui_log(true, "ui: i2c scan found no devices on SDA16/SCL15\n");
  Wire.end();
}

void begin() {
  touch_i2c_probe();
  g_lcd.init();
  ui_log(true, "ui: touch driver %s\n", g_lcd.touch() ? "attached" : "missing");
  g_lcd.setRotation(0);  // portrait
  g_lcd.setBrightness(150);

  lv_init();
  lv_tick_set_cb(tick_cb);

  const size_t buf_bytes = kScreenW * kBufLines * sizeof(uint16_t);
  g_buf1 = static_cast<uint8_t*>(heap_caps_malloc(buf_bytes, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
  g_buf2 = static_cast<uint8_t*>(heap_caps_malloc(buf_bytes, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
  if (!g_buf1 || !g_buf2) {
    ui_log(true, "ui: display buffer alloc failed\n");
    return;
  }

  g_disp = lv_display_create(kScreenW, kScreenH);
  lv_display_set_color_format(g_disp, LV_COLOR_FORMAT_RGB565);
  lv_display_set_buffers(g_disp, g_buf1, g_buf2, buf_bytes, LV_DISPLAY_RENDER_MODE_PARTIAL);
  lv_display_set_flush_cb(g_disp, flush_cb);

  lv_indev_t* indev = lv_indev_create();
  lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
  lv_indev_set_read_cb(indev, touch_cb);

  build_ui();
}

void poll() {
  if (!g_disp) return;
  lv_timer_handler();
}

void update(const Snapshot& s) {
  static uint32_t last_summary = 0;
  if (millis() - last_summary >= 5000) {
    last_summary = millis();
    wlc::usb_cdc_log("ui: --- boot probe ---\n");
    wlc::usb_cdc_log(g_boot_summary.c_str());
  }
  if (!g_disp) return;

  lv_label_set_text(g_host_lbl, s.hostname.empty() ? "unprovisioned" : s.hostname.c_str());

  // [unverified] assumes a 1:2 divider on the battery sense line; check the
  // schematic before showing a percentage.
  const uint32_t mv = analogReadMilliVolts(kBatteryAdcGpio) * 2;
  char buf[160];
  snprintf(buf, sizeof(buf), "%lu.%02lu V", (unsigned long)(mv / 1000), (unsigned long)((mv % 1000) / 10));
  lv_label_set_text(g_batt_lbl, buf);

  snprintf(buf, sizeof(buf), "%s\nSecurity: %s\nMode: %s",
           s.provisioned ? "Provisioned" : "NOT provisioned",
           s.security_tier.c_str(), s.deployment_mode.c_str());
  lv_label_set_text(g_home_lbl, buf);

  std::string rows;
  for (const auto& p : s.ports) {
    char line[96];
    snprintf(line, sizeof(line), "%s  %lu  %s\n  rx %llu  tx %llu\n", p.path.c_str(),
             (unsigned long)p.baud, p.online ? "ONLINE" : "offline",
             (unsigned long long)p.rx_bytes, (unsigned long long)p.tx_bytes);
    rows += line;
  }
  lv_label_set_text(g_ports_lbl, rows.empty() ? "no ports" : rows.c_str());
  lv_label_set_text(g_conn_lbl, "Connection details are not built yet.");
}

}  // namespace ui
}  // namespace wlc

#endif  // WLC_HAS_UI
