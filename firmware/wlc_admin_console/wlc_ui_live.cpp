/*
 * WLAN Commander Admin & Console Sensor Firmware
 * Copyright (c) 2026 Kevin Franzen / WLAN Geeks LLC
 * SPDX-License-Identifier: MIT
 */

#include "wlc_ui.h"
#include "wlc_ui_live.h"

#if WLC_HAS_UI

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <lvgl.h>

#include <algorithm>
#include <map>
#include <memory>
#include <mutex>

#include "wlc_term.h"
#include "wlc_term_font.h"

namespace wlc {
namespace ui {
namespace {

constexpr int kBarHeight = 32;
constexpr int kHistoryRows = 400;  // about 80 KB of PSRAM per port in 80 columns
constexpr size_t kMaxPorts = 6;

// The usual 16 terminal colours, with the dark ones light enough for a black background.
constexpr uint32_t kColours[16] = {0x000000, 0xE05050, 0x4CC764, 0xD0A020, 0x5C9CF5, 0xC678DD, 0x40B8C8, 0xD8D8D8,
                                   0x808080, 0xFF7070, 0x70E888, 0xFFD050, 0x8CBCFF, 0xE8A0F8, 0x70E0F0, 0xFFFFFF};

std::mutex g_mu;  // guards the terminals: bytes arrive on other tasks
std::map<std::string, std::unique_ptr<Terminal>> g_terms;
int g_cols = 80, g_rows = 24;
bool g_keep = false;  // until the settings are known

lv_obj_t* g_page = nullptr;
lv_obj_t* g_title = nullptr;
lv_obj_t* g_state = nullptr;
lv_obj_t* g_canvas = nullptr;
uint16_t* g_pixels = nullptr;
int g_width = 0, g_height = 0;
uint16_t g_palette[16];

std::string g_port;
std::string g_settings;
int g_back = 0;           // rows scrolled back
uint64_t g_seen = 0;      // Terminal::scrolled_rows() at the last drawing
int g_drag = 0;
int g_cursor = -1;        // row the cursor was drawn on
bool g_redraw = false;

Terminal* term(const std::string& port) {  // g_mu held
  auto it = g_terms.find(port);
  if (it != g_terms.end()) return it->second.get();
  if (g_terms.size() >= kMaxPorts) return nullptr;
  return (g_terms[port] = std::unique_ptr<Terminal>(new Terminal(g_cols, g_rows, kHistoryRows))).get();
}

void draw_row(const TermCell* cells, int row, int cursor_col) {
  uint16_t* out = g_pixels + row * kTermFontHeight * g_width;
  for (int c = 0; c < g_cols; c++) {
    const TermCell& cell = cells[c];
    uint16_t fg = g_palette[cell.attr & 0x0F], bg = g_palette[(cell.attr >> 4) & 0x07];
    if (((cell.attr & 0x80) != 0) != (c == cursor_col)) std::swap(fg, bg);
    const uint8_t* glyph = kTermFont[cell.ch >= 32 && cell.ch < 127 ? cell.ch - 32 : '?' - 32];
    for (int y = 0; y < kTermFontHeight; y++) {
      uint16_t* p = out + y * g_width + c * kTermFontWidth;
      for (int x = 0; x < kTermFontWidth; x++) p[x] = glyph[y] & (0x80 >> x) ? fg : bg;
    }
  }
  lv_area_t area;
  lv_obj_get_coords(g_canvas, &area);
  area.y1 += row * kTermFontHeight;
  area.y2 = area.y1 + kTermFontHeight - 1;
  lv_obj_invalidate_area(g_canvas, &area);
}

void draw(bool all) {
  std::lock_guard<std::mutex> lock(g_mu);
  Terminal* t = term(g_port);
  if (!t) return;
  uint64_t dirty = t->take_dirty();
  const uint64_t moved = t->scrolled_rows() - g_seen;
  g_seen = t->scrolled_rows();
  if (g_back > 0 && moved) {
    g_back = static_cast<int>(std::min<uint64_t>(g_back + moved, t->history_size()));
    all = true;  // stays on the same text until that text itself is gone
  }
  if (g_back > 0 && !all) return;
  if (all) dirty = ~0ULL;
  const int cursor = g_back == 0 ? t->cursor_row() : -1;
  if (cursor != g_cursor && g_cursor >= 0) dirty |= 1ULL << g_cursor;
  if (cursor >= 0) dirty |= dirty ? 1ULL << cursor : 0;
  g_cursor = cursor;
  for (int r = 0; r < g_rows; r++) {
    if (dirty & (1ULL << r)) draw_row(t->row(r, g_back), r, r == cursor ? t->cursor_col() : -1);
  }
}

void update_bar() {
  const std::string name = g_port.rfind("/dev/", 0) == 0 ? g_port.substr(5) : g_port;
  const std::string title = name + "  " + g_settings;
  if (title != lv_label_get_text(g_title)) lv_label_set_text(g_title, title.c_str());
  const std::string state = g_back ? LV_SYMBOL_DOWN " " + std::to_string(g_back) : std::string("Live");
  if (state != lv_label_get_text(g_state)) lv_label_set_text(g_state, state.c_str());
}

void on_drag(lv_event_t* e) {
  if (lv_event_get_code(e) == LV_EVENT_PRESSED) {
    g_drag = 0;
    return;
  }
  lv_point_t v;
  lv_indev_get_vect(lv_indev_active(), &v);
  g_drag += v.y;
  const int rows = g_drag / kTermFontHeight;
  if (!rows) return;
  g_drag -= rows * kTermFontHeight;
  int history = 0;
  {
    std::lock_guard<std::mutex> lock(g_mu);
    if (Terminal* t = term(g_port)) history = t->history_size();
  }
  const int back = std::max(0, std::min(history, g_back + rows));  // pull down: older text
  if (back != g_back) {
    g_back = back;
    g_redraw = true;
  }
}

lv_obj_t* bar_button(const char* text, int width) {
  lv_obj_t* b = lv_button_create(g_page);
  lv_obj_set_size(b, width, kBarHeight);
  lv_obj_set_style_radius(b, 0, 0);
  lv_obj_set_style_shadow_width(b, 0, 0);
  lv_obj_set_style_bg_color(b, lv_color_hex(0x2A2D33), 0);
  lv_obj_t* l = lv_label_create(b);
  lv_obj_set_style_text_font(l, &lv_font_montserrat_16, 0);
  lv_obj_set_style_text_color(l, lv_color_white(), 0);
  lv_label_set_text(l, text);
  lv_obj_center(l);
  return b;
}

}  // namespace

void live_feed(const std::string& port, const uint8_t* data, size_t len) {
  std::lock_guard<std::mutex> lock(g_mu);
  if (!g_keep) return;
  if (Terminal* t = term(port)) t->feed(data, len);
}

void live_build(int width, int height) {
  {
    std::lock_guard<std::mutex> lock(g_mu);
    g_cols = std::min(132, width / kTermFontWidth);
    g_rows = (height - kBarHeight) / kTermFontHeight;
    g_terms.clear();
  }
  g_width = width;
  g_height = height - kBarHeight;
  for (int i = 0; i < 16; i++) g_palette[i] = lv_color_to_u16(lv_color_hex(kColours[i]));
  g_pixels = static_cast<uint16_t*>(heap_caps_calloc(g_width * g_height, sizeof(uint16_t), MALLOC_CAP_SPIRAM));
  if (!g_pixels) return;

  g_page = lv_obj_create(lv_screen_active());
  lv_obj_set_size(g_page, width, height);
  lv_obj_set_pos(g_page, 0, 0);
  lv_obj_set_style_radius(g_page, 0, 0);
  lv_obj_set_style_border_width(g_page, 0, 0);
  lv_obj_set_style_pad_all(g_page, 0, 0);
  lv_obj_set_style_bg_color(g_page, lv_color_hex(0x16181C), 0);
  lv_obj_remove_flag(g_page, LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_t* back = bar_button(LV_SYMBOL_LEFT " Back", 84);
  lv_obj_add_event_cb(back, [](lv_event_t*) { live_close(); }, LV_EVENT_CLICKED, nullptr);
  lv_obj_t* live = bar_button("Live", 84);
  lv_obj_align(live, LV_ALIGN_TOP_RIGHT, 0, 0);
  lv_obj_add_event_cb(live, [](lv_event_t*) { g_back = 0; g_redraw = true; }, LV_EVENT_CLICKED, nullptr);
  g_state = lv_obj_get_child(live, 0);
  g_title = lv_label_create(g_page);
  lv_obj_set_style_text_font(g_title, &lv_font_montserrat_16, 0);
  lv_obj_set_style_text_color(g_title, lv_color_white(), 0);
  lv_obj_set_style_text_align(g_title, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_width(g_title, width - 2 * 88);
  lv_label_set_long_mode(g_title, LV_LABEL_LONG_DOT);
  lv_label_set_text(g_title, "");
  lv_obj_align(g_title, LV_ALIGN_TOP_MID, 0, 7);

  g_canvas = lv_canvas_create(g_page);
  lv_canvas_set_buffer(g_canvas, g_pixels, g_width, g_height, LV_COLOR_FORMAT_RGB565);
  lv_obj_set_pos(g_canvas, 0, kBarHeight);
  lv_obj_add_flag(g_canvas, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(g_canvas, on_drag, LV_EVENT_PRESSED, nullptr);
  lv_obj_add_event_cb(g_canvas, on_drag, LV_EVENT_PRESSING, nullptr);
  lv_obj_add_flag(g_page, LV_OBJ_FLAG_HIDDEN);
}

void live_open(const std::string& port) {
  if (!g_page) return;
  g_port = port;
  g_back = 0;
  g_cursor = -1;
  g_redraw = true;
  lv_obj_remove_flag(g_page, LV_OBJ_FLAG_HIDDEN);
  lv_obj_move_foreground(g_page);
  live_poll(true);
}

void live_close() {
  if (g_page) lv_obj_add_flag(g_page, LV_OBJ_FLAG_HIDDEN);
}

bool live_is_open() { return g_page && !lv_obj_has_flag(g_page, LV_OBJ_FLAG_HIDDEN); }

const std::string& live_port() { return g_port; }

void live_forget() {
  std::lock_guard<std::mutex> lock(g_mu);
  for (auto& t : g_terms) t.second->clear();
  g_back = 0;
  g_redraw = true;
}

void live_forget_port(const std::string& port) {
  std::lock_guard<std::mutex> lock(g_mu);
  auto it = g_terms.find(port);
  if (it == g_terms.end()) return;
  it->second->clear();
  g_redraw = true;
}

void live_keep(bool on) {
  if (!on) live_forget();
  std::lock_guard<std::mutex> lock(g_mu);
  g_keep = on;
}

void live_set_title(const std::string& settings) { g_settings = settings; }

void live_poll(bool visible) {
  // While text streams past, five pictures a second are enough, and the serial ports come first.
  static uint32_t last = 0, wait_ms = 50;
  if (!visible || !live_is_open() || (!g_redraw && millis() - last < wait_ms)) return;
  last = millis();
  const bool all = g_redraw;
  g_redraw = false;
  const uint64_t before = g_seen;
  draw(all);
  wait_ms = g_seen - before > 2 ? 200 : 50;
  update_bar();
}

}  // namespace ui
}  // namespace wlc

#endif  // WLC_HAS_UI
