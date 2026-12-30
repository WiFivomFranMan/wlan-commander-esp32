/*
 * WLAN Commander Admin & Console Sensor Firmware
 * Copyright (c) 2026 Kevin Franzen / WLAN Geeks LLC
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "wlc_config.h"
#include "wlc_flight_recorder.h"
#include "wlc_platform.h"

#include <condition_variable>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace wlc {

struct SerialPortInfo {
  std::string path;          // e.g. /dev/ttyS1, /dev/ttyUSB0, /dev/mesh/a1b2/ttyS1
  std::string kind;          // uart | usb_vcp | mesh | virtual
  std::string description;   // e.g. MAX3232 RS-232 UART1, FTDI FT232R
  uint32_t baud = 115200;
  uint8_t data_bits = 8;
  char parity = 'N';
  uint8_t stop_bits = 1;
  bool hw_flow = false;
  bool autobaud = false;
  uint16_t paste_guard_ms = 0;
  bool online = false;
  uint32_t suggested_baud = 0;
  uint64_t rx_bytes = 0;
  uint64_t tx_bytes = 0;
  uint64_t rx_dropped_bytes = 0;
  uint32_t break_count = 0;
};

class WlcSerialPortBackend {
 public:
  virtual ~WlcSerialPortBackend() = default;
  virtual bool set_params(uint32_t baud, uint8_t data_bits, char parity, uint8_t stop_bits, bool hw_flow) = 0;
  virtual size_t write_bytes(const uint8_t* data, size_t len) = 0;
  virtual bool send_break(uint32_t duration_ms) = 0;
  virtual size_t poll_rx(uint8_t* out, size_t max_len, uint32_t* framing_errors_out = nullptr) = 0;
  virtual bool is_online() const = 0;
};

// Passive Auto-Baud candidate scorer across standard console rates
class AutoBaudScorer {
 public:
  static const std::vector<uint32_t>& candidate_rates();
  void reset();
  void observe(uint32_t current_baud, const uint8_t* data, size_t len, uint32_t framing_errors);
  uint32_t best_baud(uint32_t fallback_baud) const;
  int score_buffer(const uint8_t* data, size_t len, uint32_t framing_errors) const;

 private:
  std::map<uint32_t, int64_t> scores_;
  std::map<uint32_t, uint64_t> sample_counts_;
};

using SerialRxCallback = std::function<void(const std::string& port, const uint8_t* data, size_t len)>;

class SerialMux {
 public:
  explicit SerialMux(FlightRecorder* flight_log = nullptr);

  void set_flight_recorder(FlightRecorder* flight_log) { flight_log_ = flight_log; }
  void apply_config_defaults(const DeviceConfig& cfg);

  bool register_port(const SerialPortInfo& info, WlcSerialPortBackend* backend);
  // Waits until nobody uses the port's backend any more; after it returns the backend may be deleted.
  // The backend must end a waiting write by itself first, and the caller may not be using the port.
  void unregister_port(const std::string& path);
  bool has_port(const std::string& path) const;
  std::vector<SerialPortInfo> list_ports() const;
  bool get_port_info(const std::string& path, SerialPortInfo& out) const;

  bool set_port_params(const std::string& path, uint32_t baud, uint8_t data_bits = 8,
                       char parity = 'N', uint8_t stop_bits = 1, bool hw_flow = false,
                       bool autobaud = false, uint16_t paste_guard_ms = 0);

  size_t write_to_port(const std::string& path, const uint8_t* data, size_t len);
  bool send_break(const std::string& path, uint32_t duration_ms = 250);

  // Feed RX bytes from external/async backends (e.g., USB-OTG VCP or ESP-NOW mesh)
  void ingest_rx(const std::string& path, const uint8_t* data, size_t len, uint32_t framing_errors = 0);
  void record_rx_drop(const std::string& path, size_t dropped_bytes);

  // Poll synchronous backends (hardware UARTs / host test mocks)
  void poll_all();

  int add_rx_listener(SerialRxCallback cb);
  // Waits until a call to this listener has ended; after it returns there is none. So never call it
  // from the listener itself, or with a lock held that the listener takes.
  void remove_rx_listener(int id);

  size_t online_port_count() const;
  std::string resolve_port_or_default(const std::string& requested, const std::string& default_port) const;

 private:
  struct RxListener {
    explicit RxListener(SerialRxCallback c) : cb(std::move(c)) {}
    SerialRxCallback cb;
    std::mutex mu;  // guards the two below; never held while cb runs
    std::condition_variable ended;
    int running = 0;
    bool removed = false;
  };

  struct PortSlot {
    SerialPortInfo info;
    WlcSerialPortBackend* backend = nullptr;
    AutoBaudScorer autobaud_scorer;
    int users = 0;         // calls that are in the backend now, without mu_
    bool leaving = false;  // unregister_port() waits for them; to everybody else the port is gone
  };
  PortSlot* find_port(const std::string& path);  // mu_ is held
  const PortSlot* find_port(const std::string& path) const;
  WlcSerialPortBackend* use_port(const std::string& path, uint16_t* paste_guard_ms = nullptr);
  void end_use(const std::string& path);

  std::mutex params_mu_;  // one change of a port's speed at a time; taken before mu_
  mutable std::mutex mu_;
  std::condition_variable port_free_;
  std::map<std::string, PortSlot> ports_;
  std::map<int, std::shared_ptr<RxListener>> listeners_;
  int next_listener_id_ = 1;
  FlightRecorder* flight_log_ = nullptr;
};

#if !WLC_TARGET_HOST
// The main loop empties this. A pass can take a quarter of a second (writing the log to flash,
// drawing the screen), which is 3 KB at 115200 baud. More than 4 KB is placed in PSRAM on the S3.
constexpr int kUartRxBufferBytes = WLC_TARGET_S3 ? 32768 : 2048;

class EspUartBackend : public WlcSerialPortBackend {
 public:
  EspUartBackend(int uart_num, int tx_pin, int rx_pin, int rts_pin = -1, int cts_pin = -1);
  ~EspUartBackend() override;

  bool begin(uint32_t baud = 115200, uint8_t data_bits = 8, char parity = 'N', uint8_t stop_bits = 1, bool hw_flow = false);
  void end();
  bool set_params(uint32_t baud, uint8_t data_bits, char parity, uint8_t stop_bits, bool hw_flow) override;
  size_t write_bytes(const uint8_t* data, size_t len) override;
  bool send_break(uint32_t duration_ms) override;
  size_t poll_rx(uint8_t* out, size_t max_len, uint32_t* framing_errors_out = nullptr) override;
  bool is_online() const override { return started_; }

 private:
  int uart_num_;
  int tx_pin_;
  int rx_pin_;
  int rts_pin_;
  int cts_pin_;
  bool started_ = false;
  uint32_t current_baud_ = 115200;
};
#endif

}  // namespace wlc
