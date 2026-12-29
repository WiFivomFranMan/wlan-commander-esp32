/*
 * WLAN Commander Admin & Console Sensor Firmware
 * Copyright (c) 2026 Kevin Franzen / WLAN Geeks LLC
 * SPDX-License-Identifier: MIT
 */

#include "wlc_flight_recorder.h"
#include "wlc_crypto_auth.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

#if !WLC_TARGET_HOST
  #include <FS.h>
  #include <LittleFS.h>
#endif

namespace wlc {

// Every write opens, extends and closes a file, about 0.1 s on the S3. In pieces of 1 KB a port at
// 115200 baud kept the main loop too busy to read it. The timer in loop() still writes every 5 s.
static constexpr size_t kFlushBytes = WLC_TARGET_S3 ? 8192 : 1024;

bool MemoryLogStorage::append_chunk(const std::string& slot_name, const uint8_t* data, size_t len, size_t max_slot_bytes) {
  std::vector<uint8_t>* dst = nullptr;
  if (slot_name == "log_a") {
    dst = &slot_a_;
    a_exists_ = true;
  } else if (slot_name == "log_b") {
    dst = &slot_b_;
    b_exists_ = true;
  } else {
    return false;
  }
  if (dst->size() + len > max_slot_bytes) {
    return false;
  }
  dst->insert(dst->end(), data, data + len);
  return true;
}

bool MemoryLogStorage::read_file(const std::string& slot_name, std::vector<uint8_t>& out) {
  if (slot_name == "log_a" && a_exists_) {
    out = slot_a_;
    return true;
  }
  if (slot_name == "log_b" && b_exists_) {
    out = slot_b_;
    return true;
  }
  return false;
}

bool MemoryLogStorage::file_size(const std::string& slot_name, size_t& size_out) {
  if (slot_name == "log_a" && a_exists_) {
    size_out = slot_a_.size();
    return true;
  }
  if (slot_name == "log_b" && b_exists_) {
    size_out = slot_b_.size();
    return true;
  }
  size_out = 0;
  return false;
}

bool MemoryLogStorage::shred_file(const std::string& slot_name) {
  std::vector<uint8_t>* dst = nullptr;
  bool* exists = nullptr;
  if (slot_name == "log_a") {
    dst = &slot_a_;
    exists = &a_exists_;
  } else if (slot_name == "log_b") {
    dst = &slot_b_;
    exists = &b_exists_;
  } else {
    return false;
  }
  if (!dst->empty()) {
    random_bytes(dst->data(), dst->size());
    secure_zero(dst->data(), dst->size());
  }
  dst->clear();
  dst->shrink_to_fit();
  *exists = false;
  return true;
}

bool MemoryLogStorage::has_slot(const std::string& slot_name) const {
  if (slot_name == "log_a") return a_exists_;
  if (slot_name == "log_b") return b_exists_;
  return false;
}

const std::vector<uint8_t>* MemoryLogStorage::raw_slot(const std::string& slot_name) const {
  if (slot_name == "log_a" && a_exists_) return &slot_a_;
  if (slot_name == "log_b" && b_exists_) return &slot_b_;
  return nullptr;
}

#if !WLC_TARGET_HOST
LittleFSLogStorage::LittleFSLogStorage(const std::string& dir) : dir_(dir) {}

bool LittleFSLogStorage::init() {
  if (mounted_) return true;
  if (!LittleFS.begin(true, "/littlefs", 10, "spiffs")) {
    return false;
  }
  if (!LittleFS.exists(dir_.c_str())) {
    LittleFS.mkdir(dir_.c_str());
  }
  mounted_ = true;
  return true;
}

std::string LittleFSLogStorage::path_for(const std::string& slot_name) const {
  return dir_ + "/" + slot_name + ".bin";
}

bool LittleFSLogStorage::append_chunk(const std::string& slot_name, const uint8_t* data, size_t len, size_t max_slot_bytes) {
  if (!init()) return false;
  std::string path = path_for(slot_name);
  size_t cur_size = 0;
  file_size(slot_name, cur_size);
  if (cur_size + len > max_slot_bytes) {
    return false;
  }
  File f = LittleFS.open(path.c_str(), FILE_APPEND);
  if (!f) {
    f = LittleFS.open(path.c_str(), FILE_WRITE);
  }
  if (!f) return false;
  size_t written = f.write(data, len);
  f.close();
  return written == len;
}

bool LittleFSLogStorage::read_file(const std::string& slot_name, std::vector<uint8_t>& out) {
  if (!init()) return false;
  std::string path = path_for(slot_name);
  if (!LittleFS.exists(path.c_str())) return false;
  File f = LittleFS.open(path.c_str(), FILE_READ);
  if (!f) return false;
  size_t sz = f.size();
  out.resize(sz);
  size_t got = (sz > 0) ? f.read(out.data(), sz) : 0;
  f.close();
  out.resize(got);
  return true;
}

bool LittleFSLogStorage::file_size(const std::string& slot_name, size_t& size_out) {
  size_out = 0;
  if (!init()) return false;
  std::string path = path_for(slot_name);
  if (!LittleFS.exists(path.c_str())) return false;
  File f = LittleFS.open(path.c_str(), FILE_READ);
  if (!f) return false;
  size_out = f.size();
  f.close();
  return true;
}

bool LittleFSLogStorage::remove_file(const std::string& slot_name) {
  if (!init()) return false;
  const std::string path = path_for(slot_name);
  return !LittleFS.exists(path.c_str()) || LittleFS.remove(path.c_str());
}

bool LittleFSLogStorage::shred_file(const std::string& slot_name) {
  if (!init()) return false;
  std::string path = path_for(slot_name);
  if (!LittleFS.exists(path.c_str())) return true;

  size_t sz = 0;
  file_size(slot_name, sz);
  if (sz > 0) {
    // Two-pass overwrite (random then zero) before unlinking
    File f = LittleFS.open(path.c_str(), "r+");
    if (f) {
      uint8_t buf[512];
      size_t remaining = sz;
      f.seek(0);
      while (remaining > 0) {
        size_t chunk = std::min(remaining, sizeof(buf));
        random_bytes(buf, chunk);
        f.write(buf, chunk);
        remaining -= chunk;
      }
      f.flush();
      f.seek(0);
      std::memset(buf, 0, sizeof(buf));
      remaining = sz;
      while (remaining > 0) {
        size_t chunk = std::min(remaining, sizeof(buf));
        f.write(buf, chunk);
        remaining -= chunk;
      }
      f.flush();
      f.close();
    }
  }
  return LittleFS.remove(path.c_str());
}
#endif

FlightRecorder::FlightRecorder(WlcLogStorage* storage, size_t ram_ring_bytes, size_t persist_slot_bytes)
    : storage_(storage),
      ram_ring_bytes_(ram_ring_bytes),
      persist_slot_bytes_(persist_slot_bytes) {}

void FlightRecorder::set_storage(WlcLogStorage* storage) {
  storage_ = storage;
}

void FlightRecorder::append_ram(const std::string& formatted) {
  if (formatted.empty()) return;
  ram_ring_ += formatted;
  if (ram_ring_.size() > ram_ring_bytes_) {
    size_t excess = ram_ring_.size() - ram_ring_bytes_;
    size_t nl = ram_ring_.find('\n', excess);
    if (nl != std::string::npos && nl + 1 < ram_ring_.size()) {
      ram_ring_.erase(0, nl + 1);
    } else {
      ram_ring_.erase(0, excess);
    }
  }
  pending_flush_ += formatted;
  total_recorded_bytes_ += formatted.size();
  if (pending_flush_.size() >= kFlushBytes) {
    flush();
  }
}

void FlightRecorder::record(const std::string& port, const uint8_t* data, size_t len, uint64_t timestamp_ms) {
  if (!data || len == 0) return;
  if (line_port_ != port && !line_buf_.empty()) {
    record_line(line_port_, line_buf_, line_ts_ms_);
    line_buf_.clear();
  }
  line_port_ = port;
  if (line_buf_.empty()) line_ts_ms_ = timestamp_ms;

  for (size_t i = 0; i < len; ++i) {
    char c = static_cast<char>(data[i]);
    if (c == '\r') continue;
    if (c == '\n') {
      record_line(port, line_buf_, line_ts_ms_);
      line_buf_.clear();
      line_ts_ms_ = timestamp_ms;
    } else {
      // Sanitize control chars except tab/ESC
      unsigned char uc = static_cast<unsigned char>(c);
      if (uc >= 0x20 || uc == '\t' || uc == 0x1B) {
        line_buf_.push_back(c);
      }
      if (line_buf_.size() >= 512) {
        record_line(port, line_buf_, line_ts_ms_);
        line_buf_.clear();
        line_ts_ms_ = timestamp_ms;
      }
    }
  }
}

void FlightRecorder::record_line(const std::string& port, const std::string& line, uint64_t timestamp_ms) {
  char hdr[96];
  std::snprintf(hdr, sizeof(hdr), "[%llu|%s] ",
                static_cast<unsigned long long>(timestamp_ms),
                port.c_str());
  std::string entry = std::string(hdr) + line + "\n";
  append_ram(entry);
}

void FlightRecorder::flush() {
  if (pending_flush_.empty() || !storage_) return;
  if (!storage_->append_chunk(active_slot_,
                              reinterpret_cast<const uint8_t*>(pending_flush_.data()),
                              pending_flush_.size(),
                              persist_slot_bytes_)) {
    // Go on in the other slot, on top of what it held
    active_slot_ = (active_slot_ == "log_a") ? "log_b" : "log_a";
    storage_->remove_file(active_slot_);
    storage_->append_chunk(active_slot_,
                           reinterpret_cast<const uint8_t*>(pending_flush_.data()),
                           pending_flush_.size(),
                           persist_slot_bytes_);
  }
  pending_flush_.clear();
}

std::string FlightRecorder::read_tail(size_t max_bytes, const std::string& port_filter) const {
  std::string combined;
  if (storage_) {
    std::string older = (active_slot_ == "log_a") ? "log_b" : "log_a";
    std::vector<uint8_t> buf;
    if (storage_->read_file(older, buf) && !buf.empty()) {
      combined.append(reinterpret_cast<const char*>(buf.data()), buf.size());
    }
    buf.clear();
    if (storage_->read_file(active_slot_, buf) && !buf.empty()) {
      combined.append(reinterpret_cast<const char*>(buf.data()), buf.size());
    }
    if (!pending_flush_.empty()) {
      combined += pending_flush_;
    }
  }
  if (combined.empty()) {
    combined = ram_ring_;
  }
  if (!line_buf_.empty()) {
    char hdr[96];
    std::snprintf(hdr, sizeof(hdr), "[%llu|%s] ",
                  static_cast<unsigned long long>(line_ts_ms_),
                  line_port_.c_str());
    combined += std::string(hdr) + line_buf_ + "\n";
  }

  if (!port_filter.empty()) {
    std::string needle = "|" + port_filter + "] ";
    std::string filtered;
    size_t pos = 0;
    while (pos < combined.size()) {
      size_t nl = combined.find('\n', pos);
      std::string one = (nl == std::string::npos) ? combined.substr(pos) : combined.substr(pos, nl - pos + 1);
      if (one.find(needle) != std::string::npos) {
        filtered += one;
      }
      if (nl == std::string::npos) break;
      pos = nl + 1;
    }
    combined = std::move(filtered);
  }

  if (combined.size() > max_bytes) {
    size_t start = combined.size() - max_bytes;
    size_t nl = combined.find('\n', start);
    if (nl != std::string::npos && nl + 1 < combined.size()) {
      return combined.substr(nl + 1);
    }
    return combined.substr(start);
  }
  return combined;
}

size_t FlightRecorder::total_bytes() const {
  size_t sz = 0;
  if (storage_) {
    size_t a = 0, b = 0;
    storage_->file_size("log_a", a);
    storage_->file_size("log_b", b);
    sz = a + b + pending_flush_.size();
  } else {
    sz = ram_ring_.size();
  }
  return std::max(sz, total_recorded_bytes_);
}

bool FlightRecorder::shred_and_clear() {
  if (!ram_ring_.empty()) {
    secure_zero(&ram_ring_[0], ram_ring_.size());
    ram_ring_.clear();
  }
  if (!pending_flush_.empty()) {
    secure_zero(&pending_flush_[0], pending_flush_.size());
    pending_flush_.clear();
  }
  if (!line_buf_.empty()) {
    secure_zero(&line_buf_[0], line_buf_.size());
    line_buf_.clear();
  }
  total_recorded_bytes_ = 0;
  bool ok = true;
  if (storage_) {
    ok &= storage_->shred_file("log_a");
    ok &= storage_->shred_file("log_b");
  }
  return ok;
}

}  // namespace wlc
