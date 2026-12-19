/*
 * WLAN Commander Admin & Console Sensor Firmware
 * Copyright (c) 2026 Kevin Franzen / WLAN Geeks LLC
 * SPDX-License-Identifier: MIT
 */

#include "wlc_ble_frag.h"

#include <algorithm>

namespace wlc {

size_t ble_att_payload_limit(size_t att_mtu) {
  const size_t mtu = std::min(std::max(att_mtu, kBleAttMinMtu), kBleAttMaxMtu);
  return mtu - 3;
}

std::vector<std::string> ble_fragment(const std::string& msg, size_t att_mtu, uint8_t msg_id,
                                      size_t max_message_bytes) {
  std::vector<std::string> out;
  if (msg.empty() || msg.size() > max_message_bytes) return out;

  const size_t pdu_limit = ble_att_payload_limit(att_mtu);
  if (msg.size() <= pdu_limit && static_cast<uint8_t>(msg[0]) != kBleFragMarker) {
    out.push_back(msg);
    return out;
  }

  const size_t per_fragment = pdu_limit - kBleFragHeaderBytes;
  const size_t count = (msg.size() + per_fragment - 1) / per_fragment;
  if (count > 0xFFFF) return out;

  out.reserve(count);
  for (size_t i = 0; i < count; ++i) {
    const size_t off = i * per_fragment;
    const size_t take = std::min(per_fragment, msg.size() - off);
    std::string pdu;
    pdu.reserve(kBleFragHeaderBytes + take);
    pdu.push_back(static_cast<char>(kBleFragMarker));
    pdu.push_back(static_cast<char>(msg_id));
    pdu.push_back(static_cast<char>((i >> 8) & 0xFF));
    pdu.push_back(static_cast<char>(i & 0xFF));
    pdu.push_back(static_cast<char>((count >> 8) & 0xFF));
    pdu.push_back(static_cast<char>(count & 0xFF));
    pdu.append(msg, off, take);
    out.push_back(std::move(pdu));
  }
  return out;
}

BleReassembler::BleReassembler(size_t max_message_bytes, uint32_t timeout_ms)
    : max_message_bytes_(max_message_bytes), timeout_ms_(timeout_ms) {}

void BleReassembler::reset() {
  active_ = false;
  id_ = 0;
  count_ = 0;
  next_ = 0;
  started_ms_ = 0;
  buf_.clear();
  buf_.shrink_to_fit();
}

BleReassembler::Result BleReassembler::feed(const uint8_t* data, size_t len, uint64_t now_ms,
                                            std::string& out) {
  if (!data || len == 0) {
    reset();
    return Result::Error;
  }

  if (data[0] != kBleFragMarker) {
    // A whole message. A sender finishes one message before starting the next, so a
    // partial one here was abandoned.
    reset();
    if (len > max_message_bytes_) return Result::Error;
    out.assign(reinterpret_cast<const char*>(data), len);
    return Result::Complete;
  }

  if (len <= kBleFragHeaderBytes) {
    reset();
    return Result::Error;
  }
  const uint8_t id = data[1];
  const uint16_t index = static_cast<uint16_t>((data[2] << 8) | data[3]);
  const uint16_t count = static_cast<uint16_t>((data[4] << 8) | data[5]);
  const uint8_t* payload = data + kBleFragHeaderBytes;
  const size_t payload_len = len - kBleFragHeaderBytes;

  if (active_ && now_ms - started_ms_ > timeout_ms_) reset();

  if (index == 0) {
    reset();
    if (count == 0) return Result::Error;
    active_ = true;
    id_ = id;
    count_ = count;
    next_ = 0;
    started_ms_ = now_ms;
  } else if (!active_ || id != id_ || count != count_ || index != next_) {
    reset();
    return Result::Error;
  }

  if (index >= count_ || buf_.size() + payload_len > max_message_bytes_) {
    reset();
    return Result::Error;
  }
  buf_.append(reinterpret_cast<const char*>(payload), payload_len);
  ++next_;

  if (next_ < count_) return Result::Incomplete;
  out.swap(buf_);
  reset();
  return Result::Complete;
}

}  // namespace wlc
