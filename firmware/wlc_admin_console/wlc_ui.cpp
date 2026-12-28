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
#include <driver/i2s_std.h>
#include <lvgl.h>

#include <algorithm>
#include <cmath>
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

constexpr size_t kBufLines = 40;
alignas(4) uint8_t* g_buf1 = nullptr;
alignas(4) uint8_t* g_buf2 = nullptr;

// High-contrast palette. Pure black background and bright text read best on
// this IPS panel indoors and in a dim rack room.
const lv_color_t kBg = lv_color_hex(0x000000);
const lv_color_t kPanel = lv_color_hex(0x16181C);
const lv_color_t kText = lv_color_hex(0xFFFFFF);
const lv_color_t kMuted = lv_color_hex(0xC8CDD3);
const lv_color_t kAccent = lv_color_hex(0x3FA9F5);
const lv_color_t kGood = lv_color_hex(0x4CD964);
const lv_color_t kWarn = lv_color_hex(0xFFC107);
const lv_color_t kBad = lv_color_hex(0xFF5A5A);

wlc::ui::Actions g_actions;
wlc::ui::Snapshot g_last;

// Status bar
lv_obj_t* g_host_lbl = nullptr;
lv_obj_t* g_batt_lbl = nullptr;
// Home
lv_obj_t* g_home_state = nullptr;
lv_obj_t* g_home_rows = nullptr;
lv_obj_t* g_confirm_banner = nullptr;
// Ports
lv_obj_t* g_ports_list = nullptr;
// Conn
lv_obj_t* g_conn_rows = nullptr;
lv_obj_t* g_conn_qr_btn = nullptr;
// Setup
lv_obj_t* g_setup_text = nullptr;
lv_obj_t* g_setup_qr_btn = nullptr;
// QR overlay
lv_obj_t* g_qr_overlay = nullptr;
lv_obj_t* g_qr = nullptr;
lv_obj_t* g_qr_caption = nullptr;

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
    data->state = LV_INDEV_STATE_PRESSED;
    data->point.x = x;
    data->point.y = y;
  } else {
    data->state = LV_INDEV_STATE_RELEASED;
  }
}

uint32_t tick_cb() { return millis(); }

void set_text(lv_obj_t* lbl, const std::string& text) {
  if (!lbl) return;
  const char* cur = lv_label_get_text(lbl);
  if (cur && text == cur) return;  // avoid needless redraws
  lv_label_set_text(lbl, text.c_str());
}

lv_obj_t* make_label(lv_obj_t* parent, const lv_font_t* font, lv_color_t color, const char* text) {
  lv_obj_t* l = lv_label_create(parent);
  lv_obj_set_style_text_font(l, font, 0);
  lv_obj_set_style_text_color(l, color, 0);
  lv_label_set_text(l, text);
  lv_obj_set_width(l, lv_pct(100));
  lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
  return l;
}

lv_obj_t* make_button(lv_obj_t* parent, const char* text, lv_event_cb_t cb) {
  lv_obj_t* b = lv_button_create(parent);
  lv_obj_set_size(b, lv_pct(100), 52);
  lv_obj_set_style_bg_color(b, kAccent, 0);
  lv_obj_set_style_radius(b, 8, 0);
  lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, nullptr);
  lv_obj_t* l = lv_label_create(b);
  lv_obj_set_style_text_font(l, &lv_font_montserrat_20, 0);
  lv_obj_set_style_text_color(l, kBg, 0);
  lv_label_set_text(l, text);
  lv_obj_center(l);
  return b;
}

void style_page(lv_obj_t* page) {
  lv_obj_set_style_bg_color(page, kBg, 0);
  lv_obj_set_style_bg_opa(page, LV_OPA_COVER, 0);
  lv_obj_set_style_pad_all(page, 10, 0);
  lv_obj_set_style_pad_row(page, 10, 0);
  lv_obj_set_flex_flow(page, LV_FLEX_FLOW_COLUMN);
}

// Same compact payload the browser provisioner puts in its pairing QR
// (web-installer/scripts/wlc-s3-provision.mjs buildCompactPairingPayload).
// Every field is public: no keys or secrets.
std::string json_escape(const std::string& in) {
  std::string out;
  for (char c : in) {
    if (c == '"' || c == '\\') out.push_back('\\');
    if (static_cast<unsigned char>(c) >= 0x20) out.push_back(c);
  }
  return out;
}

std::string pairing_payload(const wlc::ui::Snapshot& s) {
  return std::string("{\"v\":1,\"serial\":\"") + json_escape(s.serial) +
         "\",\"hostname\":\"" + json_escape(s.hostname) +
         "\",\"ssh_fingerprint\":\"" + json_escape(s.ssh_fingerprint) +
         "\",\"deployment_mode\":\"" + json_escape(s.deployment_mode) + "\"}";
}

void on_qr_close(lv_event_t*) {
  if (g_qr_overlay) lv_obj_add_flag(g_qr_overlay, LV_OBJ_FLAG_HIDDEN);
}

void on_show_qr(lv_event_t*) {
  if (!g_qr_overlay || !g_last.provisioned) return;
  const std::string payload = pairing_payload(g_last);
  lv_qrcode_update(g_qr, payload.data(), payload.size());
  set_text(g_qr_caption, g_last.hostname + "\nScan in the WLAN Commander app\nTap anywhere to close");
  lv_obj_remove_flag(g_qr_overlay, LV_OBJ_FLAG_HIDDEN);
}

void on_identify(lv_event_t*) {
  if (g_actions.identify) g_actions.identify(10000);
}

void build_qr_overlay() {
  g_qr_overlay = lv_obj_create(lv_layer_top());
  lv_obj_set_size(g_qr_overlay, kScreenW, kScreenH);
  lv_obj_set_pos(g_qr_overlay, 0, 0);
  lv_obj_set_style_radius(g_qr_overlay, 0, 0);
  lv_obj_set_style_border_width(g_qr_overlay, 0, 0);
  lv_obj_set_style_bg_color(g_qr_overlay, lv_color_hex(0xFFFFFF), 0);
  lv_obj_set_style_bg_opa(g_qr_overlay, LV_OPA_COVER, 0);
  lv_obj_remove_flag(g_qr_overlay, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(g_qr_overlay, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(g_qr_overlay, on_qr_close, LV_EVENT_CLICKED, nullptr);

  g_qr = lv_qrcode_create(g_qr_overlay);
  lv_qrcode_set_size(g_qr, 210);
  lv_qrcode_set_dark_color(g_qr, lv_color_hex(0x000000));
  lv_qrcode_set_light_color(g_qr, lv_color_hex(0xFFFFFF));
  lv_obj_align(g_qr, LV_ALIGN_TOP_MID, 0, 14);
  lv_obj_remove_flag(g_qr, LV_OBJ_FLAG_CLICKABLE);  // taps fall through to close

  g_qr_caption = lv_label_create(g_qr_overlay);
  lv_obj_set_style_text_font(g_qr_caption, &lv_font_montserrat_16, 0);
  lv_obj_set_style_text_color(g_qr_caption, lv_color_hex(0x000000), 0);
  lv_obj_set_style_text_align(g_qr_caption, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_width(g_qr_caption, kScreenW - 16);
  lv_label_set_long_mode(g_qr_caption, LV_LABEL_LONG_WRAP);
  lv_obj_align(g_qr_caption, LV_ALIGN_BOTTOM_MID, 0, -10);
  lv_label_set_text(g_qr_caption, "");

  lv_obj_add_flag(g_qr_overlay, LV_OBJ_FLAG_HIDDEN);
}

void build_ui() {
  lv_obj_t* scr = lv_screen_active();
  lv_obj_set_style_bg_color(scr, kBg, 0);
  lv_obj_set_style_text_color(scr, kText, 0);
  lv_obj_set_style_text_font(scr, &lv_font_montserrat_20, 0);

  // Status bar (32 px)
  lv_obj_t* bar = lv_obj_create(scr);
  lv_obj_set_size(bar, kScreenW, 32);
  lv_obj_set_pos(bar, 0, 0);
  lv_obj_set_style_radius(bar, 0, 0);
  lv_obj_set_style_border_width(bar, 0, 0);
  lv_obj_set_style_pad_hor(bar, 8, 0);
  lv_obj_set_style_pad_ver(bar, 0, 0);
  lv_obj_set_style_bg_color(bar, kPanel, 0);
  lv_obj_remove_flag(bar, LV_OBJ_FLAG_SCROLLABLE);
  g_host_lbl = lv_label_create(bar);
  lv_obj_set_style_text_font(g_host_lbl, &lv_font_montserrat_16, 0);
  lv_obj_set_style_text_color(g_host_lbl, kText, 0);
  lv_label_set_text(g_host_lbl, "");
  lv_obj_align(g_host_lbl, LV_ALIGN_LEFT_MID, 0, 0);
  g_batt_lbl = lv_label_create(bar);
  lv_obj_set_style_text_font(g_batt_lbl, &lv_font_montserrat_16, 0);
  lv_obj_set_style_text_color(g_batt_lbl, kText, 0);
  lv_label_set_text(g_batt_lbl, "");
  lv_obj_align(g_batt_lbl, LV_ALIGN_RIGHT_MID, 0, 0);

  // Tabs with a 56 px bottom bar
  g_tabs = lv_tabview_create(scr);
  lv_obj_set_size(g_tabs, kScreenW, kScreenH - 32);
  lv_obj_set_pos(g_tabs, 0, 32);
  lv_tabview_set_tab_bar_position(g_tabs, LV_DIR_BOTTOM);
  lv_tabview_set_tab_bar_size(g_tabs, 56);
  lv_obj_set_style_bg_color(g_tabs, kBg, 0);

  lv_obj_t* home = lv_tabview_add_tab(g_tabs, "Home");
  lv_obj_t* ports = lv_tabview_add_tab(g_tabs, "Ports");
  lv_obj_t* conn = lv_tabview_add_tab(g_tabs, "Conn");
  lv_obj_t* setup = lv_tabview_add_tab(g_tabs, "Setup");

  lv_obj_t* tab_bar = lv_tabview_get_tab_bar(g_tabs);
  lv_obj_set_style_bg_color(tab_bar, kPanel, 0);
  lv_obj_set_style_bg_opa(tab_bar, LV_OPA_COVER, 0);
  for (uint32_t i = 0; i < lv_obj_get_child_count(tab_bar); i++) {
    lv_obj_t* b = lv_obj_get_child(tab_bar, i);
    lv_obj_set_style_text_font(b, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(b, kText, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_color(b, kAccent, LV_STATE_CHECKED);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_STATE_CHECKED);
    lv_obj_set_style_text_color(b, kBg, LV_STATE_CHECKED);
    lv_obj_set_style_border_width(b, 0, LV_STATE_CHECKED);
  }

  // Home
  style_page(home);
  g_home_state = make_label(home, &lv_font_montserrat_28, kWarn, "Starting");
  g_confirm_banner = make_label(home, &lv_font_montserrat_16, kWarn,
                                "A config change is waiting for confirmation. It rolls back on its own if not confirmed.");
  lv_obj_add_flag(g_confirm_banner, LV_OBJ_FLAG_HIDDEN);
  g_home_rows = make_label(home, &lv_font_montserrat_20, kText, "");
  make_button(home, "Find me (LED + beep)", on_identify);

  // Ports
  style_page(ports);
  g_ports_list = make_label(ports, &lv_font_montserrat_20, kText, "No ports");

  // Conn
  style_page(conn);
  g_conn_rows = make_label(conn, &lv_font_montserrat_20, kText, "");
  g_conn_qr_btn = make_button(conn, "Show pairing QR", on_show_qr);

  // Setup
  style_page(setup);
  g_setup_text = make_label(setup, &lv_font_montserrat_20, kText, "");
  g_setup_qr_btn = make_button(setup, "Show pairing QR", on_show_qr);

  build_qr_overlay();
}

std::string short_fp(const std::string& fp) {
  // "SHA256:abcd...wxyz" so it fits one line at 20 px
  const std::string pfx = "SHA256:";
  std::string body = fp.compare(0, pfx.size(), pfx) == 0 ? fp.substr(pfx.size()) : fp;
  if (body.size() > 12) body = body.substr(0, 6) + "..." + body.substr(body.size() - 6);
  return body;
}

std::string usb_role_text(const std::string& role) {
  if (role == "device_composite") return "network + serial";
  if (role == "device_hid_kvm") return "keyboard + serial";
  if (role == "otg_host_vcp") return "host for console cables";
  return role;
}

std::string fmt_bytes(uint64_t b) {
  char buf[24];
  if (b >= 1024ULL * 1024ULL) {
    snprintf(buf, sizeof(buf), "%.1fM", b / (1024.0 * 1024.0));
  } else if (b >= 1024ULL) {
    snprintf(buf, sizeof(buf), "%.1fK", b / 1024.0);
  } else {
    snprintf(buf, sizeof(buf), "%lu", (unsigned long)b);
  }
  return buf;
}

}  // namespace


// ---------------------------------------------------------------------------
// Find tone: ESP32-S3 I2S -> ES8311 codec (I2C 0x18 on the touch bus) ->
// FM8002E speaker amp (enable on GPIO1, low = on). Pins from the LCDWiki
// ES3C28P page; register values follow Espressif's ES8311 driver for
// 16 kHz with MCLK = 256 x fs. Not yet verified on the board.
// ---------------------------------------------------------------------------
namespace {

constexpr int kAmpEnGpio = 1;
constexpr int kCodecAddr = 0x18;
constexpr uint32_t kSampleRate = 16000;

i2s_chan_handle_t g_i2s_tx = nullptr;
bool g_audio_ok = false;
volatile bool g_tone_busy = false;

bool codec_write(uint8_t reg, uint8_t val) {
  // Use LovyanGFX's I2C on port 0 (already set up for touch) instead of
  // Wire, so the two drivers do not fight over the same bus.
  return lgfx::i2c::writeRegister8(0, kCodecAddr, reg, val, 0, 100000).has_value();
}

bool codec_init() {
  static const uint8_t seq[][2] = {
      {0x00, 0x1F}, {0x00, 0x00}, {0x00, 0x80},  // reset, then power on as I2S slave
      {0x01, 0x3F},                              // all clocks on, MCLK from pin
      {0x02, 0x00},                              // pre-divide 1, multiply 1 (256 fs)
      {0x03, 0x10}, {0x04, 0x10},                // ADC / DAC oversampling
      {0x05, 0x00},                              // ADC / DAC clock divide 1
      {0x06, 0x03}, {0x07, 0x00}, {0x08, 0xFF},  // BCLK / LRCK dividers
      {0x09, 0x0C}, {0x0A, 0x0C},                // serial in / out: I2S, 16 bit
      {0x0B, 0x00}, {0x0C, 0x00},
      {0x0D, 0x01}, {0x0E, 0x02},                // analog power up
      {0x12, 0x00}, {0x13, 0x10},                // DAC on, output driver on
      {0x1C, 0x6A}, {0x37, 0x08},                // bypass DAC equalizer
      {0x31, 0x00},                              // DAC unmuted
      {0x32, 0xB4},                              // DAC volume (0xBF = 0 dB)
  };
  for (const auto& r : seq) {
    if (!codec_write(r[0], r[1])) return false;
    if (r[0] == 0x00) delay(5);
  }
  return true;
}

bool i2s_init() {
  i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
  chan_cfg.auto_clear = true;
  if (i2s_new_channel(&chan_cfg, &g_i2s_tx, nullptr) != ESP_OK) return false;

  i2s_std_config_t cfg{};
  cfg.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(kSampleRate);
  cfg.clk_cfg.mclk_multiple = I2S_MCLK_MULTIPLE_256;
  cfg.slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO);
  cfg.gpio_cfg.mclk = GPIO_NUM_4;
  cfg.gpio_cfg.bclk = GPIO_NUM_5;
  cfg.gpio_cfg.ws = GPIO_NUM_7;
  cfg.gpio_cfg.dout = GPIO_NUM_8;
  cfg.gpio_cfg.din = I2S_GPIO_UNUSED;
  if (i2s_channel_init_std_mode(g_i2s_tx, &cfg) != ESP_OK) return false;
  return i2s_channel_enable(g_i2s_tx) == ESP_OK;
}

void play_tone(uint32_t freq_hz, uint32_t ms, int16_t amp) {
  static int16_t buf[256 * 2];  // stereo frames
  const uint32_t total = kSampleRate * ms / 1000;
  uint32_t done = 0;
  float phase = 0.0f;
  const float step = 2.0f * 3.14159265f * freq_hz / kSampleRate;
  while (done < total) {
    const uint32_t n = std::min<uint32_t>(256, total - done);
    for (uint32_t i = 0; i < n; i++) {
      // short fade in and out to avoid clicks
      const uint32_t pos = done + i;
      float env = 1.0f;
      const uint32_t fade = kSampleRate / 200;  // 5 ms
      if (pos < fade) env = (float)pos / fade;
      if (total - pos < fade) env = (float)(total - pos) / fade;
      const int16_t v = (int16_t)(amp * env * sinf(phase));
      buf[i * 2] = v;
      buf[i * 2 + 1] = v;
      phase += step;
      if (phase > 2.0f * 3.14159265f) phase -= 2.0f * 3.14159265f;
    }
    size_t written = 0;
    i2s_channel_write(g_i2s_tx, buf, n * 2 * sizeof(int16_t), &written, pdMS_TO_TICKS(200));
    done += n;
  }
}

void tone_task(void*) {
  digitalWrite(kAmpEnGpio, LOW);  // amp on
  delay(20);
  // Three rising chirps, twice: about 2.5 s of sound in total.
  for (int round = 0; round < 2; round++) {
    play_tone(1500, 150, 9000);
    play_tone(2000, 150, 9000);
    play_tone(2600, 220, 9000);
    play_tone(1, 600, 0);  // silence
  }
  digitalWrite(kAmpEnGpio, HIGH);  // amp off (no idle hiss)
  g_tone_busy = false;
  vTaskDelete(nullptr);
}

void audio_init() {
  pinMode(kAmpEnGpio, OUTPUT);
  digitalWrite(kAmpEnGpio, HIGH);  // keep the amp off until needed
  if (!i2s_init()) {  // codec needs MCLK running before it is configured
    ui_log(true, "ui: audio i2s init failed\n");
    return;
  }
  if (!codec_init()) {
    ui_log(true, "ui: audio codec ES8311 not answering at 0x18\n");
    return;
  }
  g_audio_ok = true;
  ui_log(true, "ui: audio ready\n");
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

void begin(const Actions& actions) {
  g_actions = actions;
  touch_i2c_probe();
  g_lcd.init();
  ui_log(true, "ui: touch driver %s\n", g_lcd.touch() ? "attached" : "missing");
  audio_init();
  g_lcd.setRotation(0);  // portrait
  g_lcd.setBrightness(255);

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

  // Dark default theme first, then our own high-contrast styles on top.
  lv_theme_t* th = lv_theme_default_init(g_disp, kAccent, kGood, true, &lv_font_montserrat_20);
  lv_display_set_theme(g_disp, th);

  lv_indev_t* indev = lv_indev_create();
  lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
  lv_indev_set_read_cb(indev, touch_cb);

  build_ui();
}

void poll() {
  if (!g_disp) return;
  lv_timer_handler();
}

void find_tone() {
  if (!g_audio_ok || g_tone_busy) return;
  g_tone_busy = true;
  if (xTaskCreate(tone_task, "wlc_tone", 4096, nullptr, 3, nullptr) != pdPASS) {
    g_tone_busy = false;
  }
}

void update(const Snapshot& s) {
  static uint32_t last_summary = 0;
  if (millis() - last_summary >= 5000) {
    last_summary = millis();
    wlc::usb_cdc_log("ui: --- boot probe ---\n");
    wlc::usb_cdc_log(g_boot_summary.c_str());
  }
  if (!g_disp) return;
  g_last = s;
  char buf[192];

  // Status bar
  set_text(g_host_lbl, s.hostname.empty() ? "wlc-console" : s.hostname);
  // [unverified] assumes a 1:2 divider on the battery sense line; check the
  // schematic before showing a percentage.
  const uint32_t mv = analogReadMilliVolts(kBatteryAdcGpio) * 2;
  snprintf(buf, sizeof(buf), "%lu.%02lu V", (unsigned long)(mv / 1000), (unsigned long)((mv % 1000) / 10));
  set_text(g_batt_lbl, buf);

  // Home
  size_t online = 0;
  for (const auto& p : s.ports) online += p.online ? 1 : 0;
  if (s.provisioned) {
    set_text(g_home_state, "Ready");
    lv_obj_set_style_text_color(g_home_state, kGood, 0);
  } else {
    set_text(g_home_state, "Not set up");
    lv_obj_set_style_text_color(g_home_state, kWarn, 0);
  }
  if (s.pending_confirm) {
    lv_obj_remove_flag(g_confirm_banner, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_add_flag(g_confirm_banner, LV_OBJ_FLAG_HIDDEN);
  }
  snprintf(buf, sizeof(buf), "Ports online: %u of %u\nUSB: %s\nSecurity: %s",
           (unsigned)online, (unsigned)s.ports.size(), usb_role_text(s.usb_role).c_str(),
           s.security_tier == "gobag_rescue" ? "rescue" : "keys only");
  set_text(g_home_rows, buf);

  // Ports
  std::string rows;
  for (const auto& p : s.ports) {
    std::string name = p.path.rfind("/dev/", 0) == 0 ? p.path.substr(5) : p.path;
    snprintf(buf, sizeof(buf), "%s  %s\n%lu baud\nrx %s  tx %s\n\n", name.c_str(),
             p.online ? "ONLINE" : "offline", (unsigned long)p.baud,
             fmt_bytes(p.rx_bytes).c_str(), fmt_bytes(p.tx_bytes).c_str());
    rows += buf;
  }
  set_text(g_ports_list, rows.empty() ? "No ports" : rows);

  // Conn (public information only)
  std::string conn = "Bluetooth\n  " + (s.hostname.empty() ? std::string("off") : s.hostname) + "\n";
  conn += "USB\n  " + usb_role_text(s.usb_role) + "\n";
  if (!s.usb_ip.empty()) conn += "  " + s.usb_ip + "\n";
  if (s.provisioned) {
    conn += "SSH\n  port 22\n  key " + short_fp(s.ssh_fingerprint);
  } else {
    conn += "SSH\n  off until set up";
  }
  set_text(g_conn_rows, conn);
  if (s.provisioned) {
    lv_obj_remove_state(g_conn_qr_btn, LV_STATE_DISABLED);
    lv_obj_remove_state(g_setup_qr_btn, LV_STATE_DISABLED);
  } else {
    lv_obj_add_state(g_conn_qr_btn, LV_STATE_DISABLED);
    lv_obj_add_state(g_setup_qr_btn, LV_STATE_DISABLED);
  }

  // Setup
  if (s.provisioned) {
    set_text(g_setup_text,
             "This console is set up.\n\nTo add it to the WLAN Commander app, tap Show pairing QR and scan it.");
  } else {
    set_text(g_setup_text,
             "Not set up yet.\n\n"
             "1 Plug USB-C into a computer\n"
             "2 In Chrome or Edge open wlancommander.com/sensors/esp32-s3/flash\n"
             "3 Use only the Provision step and add your SSH key\n"
             "4 Come back here and tap Show pairing QR\n\n"
             "Serial " + s.serial);
  }
}

}  // namespace ui
}  // namespace wlc

#endif  // WLC_HAS_UI
