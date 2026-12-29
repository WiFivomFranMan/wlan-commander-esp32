/*
 * WLAN Commander Admin & Console Sensor Firmware
 * Copyright (c) 2026 Kevin Franzen / WLAN Geeks LLC
 * SPDX-License-Identifier: MIT
 */

// A small terminal for the live view on the screen: it turns the bytes of a serial line into rows
// of characters. It knows the VT100 and ANSI sequences that switches, routers and Linux consoles
// send. It only listens: it never answers the line. No Arduino code, so the host tests cover it.

#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace wlc {

struct TermCell {
  char ch = ' ';
  uint8_t attr = 7;  // bits 0-3: text colour (8-15 bright), 4-6: background, 7: reversed
};

class Terminal {
 public:
  Terminal(int cols, int rows, int history);

  void feed(const uint8_t* data, size_t len);
  void clear();

  int cols() const { return cols_; }
  int rows() const { return rows_; }
  int history_size() const { return history_count_; }  // rows above the screen

  // Row as seen when scrolled back by `back` rows. 0 <= row < rows().
  const TermCell* row(int row, int back = 0) const;
  int cursor_row() const { return cy_; }
  int cursor_col() const { return cx_ < cols_ ? cx_ : cols_ - 1; }

  // Grows with every row that left the top of the screen: a reader who scrolled back adds the
  // difference to stay on the same text.
  uint64_t scrolled_rows() const { return scrolled_; }

  // Rows changed since the last call, one bit each; at most 64 rows are supported.
  uint64_t take_dirty();

 private:
  enum class State { Text, Esc, EscSkip, Csi, Osc, OscEsc };

  TermCell* line(int y) { return &cells_[static_cast<size_t>(index(y)) * cols_]; }
  int index(int y) const { return (top_ + y) % total_; }
  void mark(int y) { dirty_ |= 1ULL << y; }
  void mark_all() { dirty_ = rows_ >= 64 ? ~0ULL : (1ULL << rows_) - 1; }
  void blank(int y, int from, int to);
  void scroll_up(int top, int bottom, int n);
  void scroll_down(int top, int bottom, int n);
  void line_feed();
  void put(char c);
  void codepoint(uint32_t cp);
  void csi(char final);
  void sgr();
  int arg(size_t i, int fallback) const;

  int cols_, rows_, total_;
  std::vector<TermCell> cells_;  // ring of rows: history, then the screen
  int top_ = 0;                  // ring row of the first screen row
  int history_count_ = 0;
  uint64_t scrolled_ = 0;
  uint64_t dirty_ = 0;

  int cx_ = 0, cy_ = 0, saved_x_ = 0, saved_y_ = 0;
  int region_top_ = 0, region_bottom_;
  uint8_t attr_ = 7;
  bool bold_ = false, wrap_ = true, graphics_ = false;

  State state_ = State::Text;
  char esc_first_ = 0;
  char private_ = 0;
  std::vector<int> args_;
  uint32_t utf8_ = 0;
  int utf8_left_ = 0;
};

}  // namespace wlc
