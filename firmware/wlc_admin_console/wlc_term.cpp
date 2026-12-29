/*
 * WLAN Commander Admin & Console Sensor Firmware
 * Copyright (c) 2026 Kevin Franzen / WLAN Geeks LLC
 * SPDX-License-Identifier: MIT
 */

#include "wlc_term.h"

#include <algorithm>

namespace wlc {

Terminal::Terminal(int cols, int rows, int history)
    : cols_(std::max(1, cols)), rows_(std::max(1, std::min(64, rows))), total_(rows_ + std::max(0, history)),
      cells_(static_cast<size_t>(total_) * cols_), region_bottom_(rows_ - 1) {
  mark_all();
}

void Terminal::clear() {
  std::fill(cells_.begin(), cells_.end(), TermCell{});
  top_ = history_count_ = 0;
  cx_ = cy_ = saved_x_ = saved_y_ = region_top_ = 0;
  region_bottom_ = rows_ - 1;
  attr_ = 7;
  bold_ = graphics_ = false;
  wrap_ = true;
  state_ = State::Text;
  utf8_left_ = 0;
  mark_all();
}

const TermCell* Terminal::row(int row, int back) const {
  back = std::max(0, std::min(back, history_count_));
  const int i = ((top_ + row - back) % total_ + total_) % total_;
  return &cells_[static_cast<size_t>(i) * cols_];
}

uint64_t Terminal::take_dirty() {
  const uint64_t d = dirty_;
  dirty_ = 0;
  return d;
}

void Terminal::blank(int y, int from, int to) {
  TermCell* l = line(y);
  TermCell empty;
  empty.attr = static_cast<uint8_t>((attr_ & 0x70) | 7);  // erased cells keep the background colour
  for (int x = std::max(0, from); x < std::min(cols_, to); x++) l[x] = empty;
  mark(y);
}

void Terminal::scroll_up(int top, int bottom, int n) {
  n = std::min(n, bottom - top + 1);
  if (n <= 0) return;
  if (top == 0 && bottom == rows_ - 1) {
    // The whole screen moves: the ring turns and the top rows become history.
    top_ = (top_ + n) % total_;
    history_count_ = std::min(total_ - rows_, history_count_ + n);
    scrolled_ += n;
  } else {
    for (int y = top; y + n <= bottom; y++) std::copy_n(line(y + n), cols_, line(y));
  }
  for (int y = bottom - n + 1; y <= bottom; y++) blank(y, 0, cols_);
  for (int y = top; y <= bottom; y++) mark(y);
}

void Terminal::scroll_down(int top, int bottom, int n) {
  n = std::min(n, bottom - top + 1);
  if (n <= 0) return;
  for (int y = bottom; y - n >= top; y--) std::copy_n(line(y - n), cols_, line(y));
  for (int y = top; y < top + n; y++) blank(y, 0, cols_);
  for (int y = top; y <= bottom; y++) mark(y);
}

void Terminal::line_feed() {
  mark(cy_);
  if (cy_ == region_bottom_) {
    scroll_up(region_top_, region_bottom_, 1);
  } else if (cy_ < rows_ - 1) {
    cy_++;
  }
  mark(cy_);
}

void Terminal::put(char c) {
  if (cx_ >= cols_) {  // the last column was filled before: wrap now, not then
    if (wrap_) {
      cx_ = 0;
      line_feed();
    } else {
      cx_ = cols_ - 1;
    }
  }
  TermCell& cell = line(cy_)[cx_];
  cell.ch = c;
  cell.attr = bold_ && (attr_ & 0x08) == 0 ? attr_ | 0x08 : attr_;
  cx_++;
  mark(cy_);
}

void Terminal::codepoint(uint32_t cp) {
  if (cp < 0x80) return put(static_cast<char>(cp));
  if (cp == 0xA0) return put(' ');
  if (cp >= 0x2500 && cp <= 0x257F) {  // frames
    if (cp == 0x2500 || cp == 0x2501 || cp == 0x2550) return put('-');
    if (cp == 0x2502 || cp == 0x2503 || cp == 0x2551) return put('|');
    return put('+');
  }
  if (cp >= 0x2580 && cp <= 0x259F) return put('#');
  if (cp == 0x2018 || cp == 0x2019) return put('\'');
  if (cp == 0x201C || cp == 0x201D) return put('"');
  if (cp == 0x2013 || cp == 0x2014) return put('-');
  if (cp == 0x2022) return put('*');
  put('?');
}

int Terminal::arg(size_t i, int fallback) const {
  return i < args_.size() && args_[i] > 0 ? args_[i] : fallback;
}

void Terminal::sgr() {
  if (args_.empty()) args_.push_back(0);
  for (size_t i = 0; i < args_.size(); i++) {
    const int a = args_[i];
    if (a == 0) { attr_ = 7; bold_ = false; }
    else if (a == 1) bold_ = true;
    else if (a == 22) bold_ = false;
    else if (a == 7) attr_ |= 0x80;
    else if (a == 27) attr_ &= 0x7F;
    else if (a >= 30 && a <= 37) attr_ = (attr_ & 0xF0) | (a - 30);
    else if (a == 39) attr_ = (attr_ & 0xF0) | 7;
    else if (a >= 40 && a <= 47) attr_ = (attr_ & 0x8F) | ((a - 40) << 4);
    else if (a == 49) attr_ = attr_ & 0x8F;
    else if (a >= 90 && a <= 97) attr_ = (attr_ & 0xF0) | (a - 90 + 8);
    else if (a == 38 || a == 48) {  // 256 or 24-bit colours: only the first 16 exist here
      const int kind = i + 1 < args_.size() ? args_[i + 1] : 0;
      if (kind == 5 && i + 2 < args_.size()) {
        const int c = args_[i + 2];
        if (a == 38) attr_ = (attr_ & 0xF0) | (c < 16 ? c : 7);
        else attr_ = (attr_ & 0x8F) | ((c < 16 ? c & 7 : 0) << 4);
        i += 2;
      } else if (kind == 2) {
        i += 4;
      }
    }
  }
}

void Terminal::csi(char f) {
  const int n = arg(0, 1);
  if (private_) {
    if (private_ == '?' && (f == 'h' || f == 'l')) {
      for (int a : args_) {
        if (a == 7) wrap_ = f == 'h';
        if (a == 47 || a == 1047 || a == 1049) {  // full-screen programs: start on an empty page
          for (int y = 0; y < rows_; y++) blank(y, 0, cols_);
          cx_ = cy_ = 0;
        }
      }
    }
    return;
  }
  mark(cy_);
  if (cx_ >= cols_) cx_ = cols_ - 1;
  switch (f) {
    case 'A': cy_ = std::max(cy_ >= region_top_ ? region_top_ : 0, cy_ - n); break;
    case 'B': case 'e': cy_ = std::min(cy_ <= region_bottom_ ? region_bottom_ : rows_ - 1, cy_ + n); break;
    case 'C': case 'a': cx_ = std::min(cols_ - 1, cx_ + n); break;
    case 'D': cx_ = std::max(0, cx_ - n); break;
    case 'E': cx_ = 0; cy_ = std::min(rows_ - 1, cy_ + n); break;
    case 'F': cx_ = 0; cy_ = std::max(0, cy_ - n); break;
    case 'G': case '`': cx_ = std::min(cols_, n) - 1; break;
    case 'd': cy_ = std::min(rows_, n) - 1; break;
    case 'H': case 'f':
      cy_ = std::min(rows_, n) - 1;
      cx_ = std::min(cols_, arg(1, 1)) - 1;
      break;
    case 'J': {
      const int k = arg(0, 0);
      if (k == 0) {
        blank(cy_, cx_, cols_);
        for (int y = cy_ + 1; y < rows_; y++) blank(y, 0, cols_);
      } else if (k == 1) {
        for (int y = 0; y < cy_; y++) blank(y, 0, cols_);
        blank(cy_, 0, cx_ + 1);
      } else {
        for (int y = 0; y < rows_; y++) blank(y, 0, cols_);
      }
      break;
    }
    case 'K': {
      const int k = arg(0, 0);
      blank(cy_, k == 0 ? cx_ : 0, k == 1 ? cx_ + 1 : cols_);
      break;
    }
    case 'L': if (cy_ >= region_top_ && cy_ <= region_bottom_) scroll_down(cy_, region_bottom_, n); break;
    case 'M':
      if (cy_ >= region_top_ && cy_ <= region_bottom_) {
        // Deleted rows are not history, even when the cursor is on the first row.
        const int count = std::min(n, region_bottom_ - cy_ + 1);
        for (int y = cy_; y + count <= region_bottom_; y++) std::copy_n(line(y + count), cols_, line(y));
        for (int y = region_bottom_ - count + 1; y <= region_bottom_; y++) blank(y, 0, cols_);
        for (int y = cy_; y <= region_bottom_; y++) mark(y);
      }
      break;
    case 'P': case '@': {
      TermCell* l = line(cy_);
      const int count = std::min(n, cols_ - cx_);
      if (f == 'P') {
        std::copy(l + cx_ + count, l + cols_, l + cx_);
        blank(cy_, cols_ - count, cols_);
      } else {
        std::copy_backward(l + cx_, l + cols_ - count, l + cols_);
        blank(cy_, cx_, cx_ + count);
      }
      break;
    }
    case 'X': blank(cy_, cx_, cx_ + n); break;
    case 'S': scroll_up(region_top_, region_bottom_, n); break;
    case 'T': scroll_down(region_top_, region_bottom_, n); break;
    case 'm': sgr(); break;
    case 'r': {
      const int t = arg(0, 1) - 1, b = std::min(rows_, arg(1, rows_)) - 1;
      if (t < b) {
        region_top_ = t;
        region_bottom_ = b;
        cx_ = cy_ = 0;
      }
      break;
    }
    case 's': saved_x_ = cx_; saved_y_ = cy_; break;
    case 'u': cx_ = saved_x_; cy_ = saved_y_; break;
    default: break;
  }
  mark(cy_);
}

void Terminal::feed(const uint8_t* data, size_t len) {
  for (size_t i = 0; i < len; i++) {
    const uint8_t b = data[i];

    if (state_ == State::Osc || state_ == State::OscEsc) {  // window titles and the like
      if (b == 0x07 || (state_ == State::OscEsc && b == '\\')) state_ = State::Text;
      else if (b == '\n') state_ = State::Text;  // cut off: do not swallow the rest of the session
      else state_ = b == 0x1B ? State::OscEsc : State::Osc;
      continue;
    }

    if (b < 0x20 || b == 0x7F) {  // control characters work inside sequences too
      utf8_left_ = 0;
      switch (b) {
        case 0x08: mark(cy_); cx_ = std::max(0, std::min(cx_, cols_ - 1) - 1); break;
        case 0x09: mark(cy_); cx_ = std::min(cols_ - 1, (cx_ / 8 + 1) * 8); break;
        case 0x0A: case 0x0B: case 0x0C: line_feed(); break;
        case 0x0D: mark(cy_); cx_ = 0; break;
        case 0x18: case 0x1A: state_ = State::Text; break;
        case 0x1B: state_ = State::Esc; break;
        default: break;
      }
      continue;
    }

    switch (state_) {
      case State::Esc:
        state_ = State::Text;
        switch (b) {
          case '[': state_ = State::Csi; args_.clear(); private_ = 0; break;
          case ']': case 'P': case 'X': case '^': case '_': state_ = State::Osc; break;
          case '(': case ')': case '*': case '+': case '#': case '%': case ' ':
            state_ = State::EscSkip; esc_first_ = static_cast<char>(b); break;
          case '7': saved_x_ = std::min(cx_, cols_ - 1); saved_y_ = cy_; break;
          case '8': mark(cy_); cx_ = saved_x_; cy_ = saved_y_; mark(cy_); break;
          case 'D': line_feed(); break;
          case 'E': cx_ = 0; line_feed(); break;
          case 'M':
            mark(cy_);
            if (cy_ == region_top_) scroll_down(region_top_, region_bottom_, 1);
            else if (cy_ > 0) cy_--;
            mark(cy_);
            break;
          case 'c':
            for (int y = 0; y < rows_; y++) { attr_ = 7; blank(y, 0, cols_); }
            cx_ = cy_ = region_top_ = 0; region_bottom_ = rows_ - 1;
            bold_ = graphics_ = false; wrap_ = true;
            break;
          default: break;
        }
        break;
      case State::EscSkip:
        if (esc_first_ == '(') graphics_ = b == '0';
        state_ = State::Text;
        break;
      case State::Csi:
        if (b >= '0' && b <= '9') {
          if (args_.empty()) args_.push_back(0);
          args_.back() = std::min(9999, args_.back() * 10 + (b - '0'));
        } else if (b == ';' || b == ':') {
          if (args_.empty()) args_.push_back(0);
          if (args_.size() < 16) args_.push_back(0);
        } else if (b >= '<' && b <= '?') {
          private_ = static_cast<char>(b);
        } else if (b >= 0x40 && b <= 0x7E) {
          csi(static_cast<char>(b));
          state_ = State::Text;
        } else if (b >= 0x80) {
          state_ = State::Text;
        } else {
          private_ = static_cast<char>(b);  // an intermediate byte: a sequence we do not know
        }
        break;
      default:
        if (b < 0x80) {
          utf8_left_ = 0;
          if (graphics_ && b >= 0x60) {
            put(b == 'q' ? '-' : b == 'x' ? '|' : b == 'a' ? '#' : (b >= 'j' && b <= 'n') || (b >= 't' && b <= 'w') ? '+' : ' ');
          } else {
            put(static_cast<char>(b));
          }
        } else if (b >= 0xC0) {
          utf8_left_ = b >= 0xF0 ? 3 : b >= 0xE0 ? 2 : 1;
          utf8_ = b & (b >= 0xF0 ? 0x07 : b >= 0xE0 ? 0x0F : 0x1F);
        } else if (utf8_left_ > 0) {
          utf8_ = (utf8_ << 6) | (b & 0x3F);
          if (--utf8_left_ == 0) codepoint(utf8_);
        } else {
          put('?');  // noise, or the wrong speed
        }
        break;
    }
  }
}

}  // namespace wlc
