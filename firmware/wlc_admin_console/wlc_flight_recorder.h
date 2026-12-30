/*
 * WLAN Commander Admin & Console Sensor Firmware
 * Copyright (c) 2026 Kevin Franzen / WLAN Geeks LLC
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "wlc_platform.h"

#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace wlc {

class WlcLogStorage {
 public:
  virtual ~WlcLogStorage() = default;
  virtual bool append_chunk(const std::string& slot_name, const uint8_t* data, size_t len, size_t max_slot_bytes) = 0;
  virtual bool read_file(const std::string& slot_name, std::vector<uint8_t>& out) = 0;
  virtual bool file_size(const std::string& slot_name, size_t& size_out) = 0;
  virtual bool shred_file(const std::string& slot_name) = 0;
  // Makes room when a slot is full. Not for a wipe: that is shred_file(), which overwrites first and
  // held up the main loop for more than four seconds here.
  virtual bool remove_file(const std::string& slot_name) { return shred_file(slot_name); }
};

class MemoryLogStorage : public WlcLogStorage {
 public:
  bool append_chunk(const std::string& slot_name, const uint8_t* data, size_t len, size_t max_slot_bytes) override;
  bool read_file(const std::string& slot_name, std::vector<uint8_t>& out) override;
  bool file_size(const std::string& slot_name, size_t& size_out) override;
  bool shred_file(const std::string& slot_name) override;

  // Test inspection
  bool has_slot(const std::string& slot_name) const;
  const std::vector<uint8_t>* raw_slot(const std::string& slot_name) const;

 private:
  std::vector<uint8_t> slot_a_;
  std::vector<uint8_t> slot_b_;
  bool a_exists_ = false;
  bool b_exists_ = false;
};

class FlightRecorder {
 public:
  explicit FlightRecorder(WlcLogStorage* storage = nullptr,
                          size_t ram_ring_bytes = 16384,
                          size_t persist_slot_bytes = 65536);

  void set_storage(WlcLogStorage* storage);
  void record(const std::string& port, const uint8_t* data, size_t len, uint64_t timestamp_ms);
  void record_line(const std::string& port, const std::string& line, uint64_t timestamp_ms);
  void flush();

  std::string read_tail(size_t max_bytes = 4096, const std::string& port_filter = "") const;
  size_t total_bytes() const;
  bool shred_and_clear();

 private:
  void record_line_locked(const std::string& port, const std::string& line, uint64_t timestamp_ms);
  void append_ram_locked(const std::string& formatted);
  void flush_with_io_lock();

  // Lock hierarchy: `io_mu_` -> `mu_`. `mu_` is a pure RAM leaf lock and is NEVER held
  // across `storage_->*` LittleFS/flash calls; `record()` takes `mu_` only and uses
  // non-blocking `try_to_lock` on `io_mu_` when opportune so UART/USB/mesh RX never stalls.
  mutable std::mutex io_mu_;
  mutable std::mutex mu_;
  WlcLogStorage* storage_ = nullptr;
  size_t ram_ring_bytes_;
  size_t persist_slot_bytes_;
  std::string ram_ring_;
  std::string pending_flush_;
  std::string active_slot_ = "log_a";
  std::string line_buf_;
  std::string line_port_;
  uint64_t line_ts_ms_ = 0;
  size_t total_recorded_bytes_ = 0;
};

#if !WLC_TARGET_HOST
class LittleFSLogStorage : public WlcLogStorage {
 public:
  explicit LittleFSLogStorage(const std::string& dir = "/wlc_logs");
  bool init();
  bool append_chunk(const std::string& slot_name, const uint8_t* data, size_t len, size_t max_slot_bytes) override;
  bool read_file(const std::string& slot_name, std::vector<uint8_t>& out) override;
  bool file_size(const std::string& slot_name, size_t& size_out) override;
  bool shred_file(const std::string& slot_name) override;
  bool remove_file(const std::string& slot_name) override;

 private:
  std::string path_for(const std::string& slot_name) const;
  std::string dir_;
  bool mounted_ = false;
};
#endif

}  // namespace wlc
