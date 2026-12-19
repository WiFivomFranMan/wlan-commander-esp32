/*
 * WLAN Commander Admin & Console Sensor Firmware
 * Copyright (c) 2026 Kevin Franzen / WLAN Geeks LLC
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace wlc {

// WLC-BLE-FRAG-v1: splits a message that does not fit one ATT PDU across several
// notifications (board -> client) or writes (client -> board) on the console and
// control characteristics. The status characteristic is not framed.
//
// A message that fits in one PDU and does not begin with 0xFE is sent as it is, so every
// short JSON message (they all begin with '{') is unchanged on the air. Anything else is
// sent as fragments, each one:
//
//   byte 0      0xFE marker (never the first byte of a JSON message)
//   byte 1      message id, chosen by the sender, the same in every fragment of a message
//   bytes 2-3   fragment index, big-endian, starting at 0
//   bytes 4-5   fragment count, big-endian, at least 1
//   bytes 6..   payload, at least one byte
//
// Fragments of one message travel in order on one characteristic (ATT keeps order on a
// connection), so a receiver accepts only the next index and drops the message on any
// gap. A fragment with index 0 always starts a new message, abandoning a partial one.
//
// Each PDU carries at most ATT_MTU - 3 bytes, the limit for a notification and for a
// write. Without this, a reply longer than that was not truncated but lost entirely:
// NimBLE refused the whole notification (found on hardware 2026-12-19 with `info`, about
// 2 KB, at MTU 512).
constexpr uint8_t kBleFragMarker = 0xFE;
constexpr size_t kBleFragHeaderBytes = 6;
constexpr size_t kBleAttMinMtu = 23;
constexpr size_t kBleAttMaxMtu = 517;

// Largest value one PDU can carry at this ATT MTU, clamped to the BLE limits.
size_t ble_att_payload_limit(size_t att_mtu);

// Splits msg into the PDUs to send at this ATT MTU. Returns one PDU holding msg itself
// when it fits and does not begin with the marker. Returns no PDUs when msg is empty or
// longer than max_message_bytes.
std::vector<std::string> ble_fragment(const std::string& msg, size_t att_mtu, uint8_t msg_id,
                                      size_t max_message_bytes);

class BleReassembler {
 public:
  enum class Result { Incomplete, Complete, Error };

  // max_message_bytes bounds what one message may reassemble to; timeout_ms bounds how
  // long a partial message is kept between its first and last fragment.
  BleReassembler(size_t max_message_bytes, uint32_t timeout_ms);

  // Feeds one received PDU. On Complete, out holds the whole message. On Error the partial
  // message is discarded; the PDU was malformed, out of order or over the size bound.
  Result feed(const uint8_t* data, size_t len, uint64_t now_ms, std::string& out);

  void reset();
  bool in_progress() const { return active_; }

 private:
  size_t max_message_bytes_;
  uint32_t timeout_ms_;
  bool active_ = false;
  uint8_t id_ = 0;
  uint16_t count_ = 0;
  uint16_t next_ = 0;
  uint64_t started_ms_ = 0;
  std::string buf_;
};

}  // namespace wlc
