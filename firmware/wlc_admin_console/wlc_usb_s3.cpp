/*
 * WLAN Commander Admin & Console Sensor Firmware
 * Copyright (c) 2026 Kevin Franzen / WLAN Geeks LLC
 * SPDX-License-Identifier: MIT
 */

#include "wlc_usb_s3.h"

// Development only: 0 builds an image without the USB network, for a computer that already has
// another sensor at 198.18.42.1. The USB serial port stays.
#ifndef WLC_USB_NETWORK
  #define WLC_USB_NETWORK 1
#endif

#if defined(CONFIG_IDF_TARGET_ESP32S3)

#include <Arduino.h>
#include <USB.h>
#include <USBCDC.h>
#include <USBHIDKeyboard.h>
#include <esp32-hal-tinyusb.h>
#include <esp_efuse.h>
#include <esp_intr_alloc.h>
#include <esp_mac.h>
#include <esp_netif.h>
#include <esp_netif_defaults.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <dhcpserver/dhcpserver.h>
#include <soc/interrupts.h>
#include <lwip/ip4_addr.h>

extern "C" {
#include "class/net/net_device.h"
#include "device/usbd_pvt.h"
#include "usb/usb_host.h"
#include "usb/usb_helpers.h"
#include "usb/usb_types_ch9.h"
}

#include <algorithm>
#include <atomic>
#include <cstring>
#include <mutex>
#include <vector>

namespace wlc {

namespace {

// =========================================================================
// Mode 1: USB-OTG Host VCP + Hub Multi-Device Driver (CDC-ACM, FTDI, CP210x, CH34x, PL2303)
// =========================================================================

enum class VcpChipType {
  CdcAcm,
  Ftdi,
  Cp210x,
  Ch34x,
  Pl2303,
};

constexpr int kMaxUsbVcpPorts = 8;

struct UsbVcpSlot;

class UsbVcpPortBackend : public WlcSerialPortBackend {
 public:
  explicit UsbVcpPortBackend(UsbVcpSlot* slot) : slot_(slot) {}
  bool set_params(uint32_t baud, uint8_t data_bits, char parity, uint8_t stop_bits, bool hw_flow) override;
  size_t write_bytes(const uint8_t* data, size_t len) override;
  bool send_break(uint32_t duration_ms) override;
  size_t poll_rx(uint8_t* out, size_t max_len, uint32_t* framing_errors_out) override;
  bool is_online() const override;

 private:
  UsbVcpSlot* slot_;
};

// One plugged-in cable (or one port of a cable with several).
struct UsbVcpSlot {
  bool in_use = false;
  std::string path;  // /dev/ttyUSB0 .. 7
  VcpChipType chip = VcpChipType::CdcAcm;
  uint8_t dev_addr = 0;
  usb_device_handle_t dev_hdl = nullptr;
  uint8_t comm_itf = 0;
  uint8_t data_itf = 0;
  uint8_t ep_in = 0;
  uint8_t ep_out = 0;
  uint16_t ep_in_mps = 64;
  uint32_t baud = 115200;
  uint8_t data_bits = 8;
  char parity = 'N';
  uint8_t stop_bits = 1;
  usb_transfer_t* in_xfer = nullptr;
  usb_transfer_t* out_xfer = nullptr;
  SemaphoreHandle_t out_done_sem = nullptr;
  UsbVcpPortBackend* backend = nullptr;
  std::atomic<bool> closing{false};
  // The USB library owns a transfer from its submission to its callback. Nothing may be freed before.
  std::atomic<bool> in_busy{false};
  std::atomic<bool> out_busy{false};
  std::mutex write_mu;     // one writer at a time: SSH, web page and app can use the same cable
  std::mutex settings_mu;  // one change of the settings, or one break, at a time

  void clear() {
    in_use = false;
    path.clear();
    dev_addr = 0;
    dev_hdl = nullptr;
    baud = 115200;
    data_bits = 8;
    parity = 'N';
    stop_bits = 1;
    in_xfer = out_xfer = nullptr;
    out_done_sem = nullptr;
    backend = nullptr;
    closing = in_busy = out_busy = false;
  }
};

struct UsbPlugEvent {
  uint8_t new_addr;                  // 0: the cable of `gone` was pulled
  usb_device_handle_t gone;
};

struct UsbHostState {
  usb_host_client_handle_t client_hdl = nullptr;
  SerialMux* mux = nullptr;
  ControlRpc* rpc = nullptr;
  bool running = false;
  std::mutex mu;
  UsbVcpSlot slots[kMaxUsbVcpPorts];
  QueueHandle_t plug_events = nullptr;
};

UsbHostState g_host;

// Shared by the one who waits for a control transfer and its callback; the last of both frees it. So a
// transfer that is answered too late does not write into freed memory.
struct CtrlWait {
  SemaphoreHandle_t done = nullptr;
  usb_transfer_t* xfer = nullptr;
  std::atomic<int> holders{2};
};

void release_ctrl(CtrlWait* w) {
  if (--w->holders > 0) return;
  if (w->xfer) usb_host_transfer_free(w->xfer);
  if (w->done) vSemaphoreDelete(w->done);
  delete w;
}

void usb_ctrl_cb(usb_transfer_t* xfer) {
  auto* w = static_cast<CtrlWait*>(xfer->context);
  xSemaphoreGive(w->done);
  release_ctrl(w);
}

void usb_out_cb(usb_transfer_t* xfer) {
  auto* s = static_cast<UsbVcpSlot*>(xfer->context);
  s->out_busy = false;
  xSemaphoreGive(s->out_done_sem);
}

// Waits for the answer, which arrives in usb_host_client_task: never call it from there.
bool submit_ctrl_sync(UsbVcpSlot* s, uint8_t bmReqType, uint8_t bRequest, uint16_t wValue, uint16_t wIndex,
                      const uint8_t* data, uint16_t wLength) {
  if (!s || !s->dev_hdl || !g_host.client_hdl || s->closing) return false;
  auto* w = new CtrlWait;
  w->done = xSemaphoreCreateBinary();
  if (!w->done || usb_host_transfer_alloc(USB_SETUP_PACKET_SIZE + wLength, 0, &w->xfer) != ESP_OK || !w->xfer) {
    w->holders = 1;
    release_ctrl(w);
    return false;
  }
  usb_transfer_t* xfer = w->xfer;
  auto* setup = reinterpret_cast<usb_setup_packet_t*>(xfer->data_buffer);
  setup->bmRequestType = bmReqType;
  setup->bRequest = bRequest;
  setup->wValue = wValue;
  setup->wIndex = wIndex;
  setup->wLength = wLength;
  if (wLength > 0 && data && !(bmReqType & 0x80)) {
    std::memcpy(xfer->data_buffer + USB_SETUP_PACKET_SIZE, data, wLength);
  }
  xfer->num_bytes = USB_SETUP_PACKET_SIZE + wLength;
  xfer->device_handle = s->dev_hdl;
  xfer->bEndpointAddress = 0;
  xfer->callback = usb_ctrl_cb;
  xfer->context = w;

  if (usb_host_transfer_submit_control(g_host.client_hdl, xfer) != ESP_OK) {
    w->holders = 1;
    release_ctrl(w);
    return false;
  }
  const bool ok = xSemaphoreTake(w->done, pdMS_TO_TICKS(1000)) == pdTRUE && xfer->status == USB_TRANSFER_STATUS_COMPLETED;
  release_ctrl(w);
  return ok;
}

uint16_t ftdi_baud_divisor(uint32_t baud, uint16_t& out_index_hi) {
  if (baud == 0) baud = 115200;
  // Base clock 3,000,000 Hz, encoded in 1/8th sub-integer steps
  static const uint8_t kFracCode[8] = {0, 3, 2, 4, 1, 5, 6, 7};
  uint32_t div8 = (3000000UL * 8UL + baud / 2) / baud;
  if (div8 < 8) div8 = 8;
  uint32_t integer = div8 >> 3;
  uint32_t frac = div8 & 0x07;
  uint32_t val = (integer & 0x3FFFU) | (static_cast<uint32_t>(kFracCode[frac]) << 14);
  out_index_hi = static_cast<uint16_t>((kFracCode[frac] >> 2) & 0x01);
  return static_cast<uint16_t>(val & 0xFFFFU);
}

void ch34x_calc_baud(uint32_t baud, uint16_t& out_divisor_val, uint16_t& out_lcr) {
  // Standard CH340/CH341 prescaler + divisor table (12MHz base)
  uint8_t factor = 0;
  uint8_t divisor = 0;
  if (baud <= 6000000) {
    uint32_t a = 1532620800UL / std::max<uint32_t>(baud, 1200);
    divisor = 3;
    while (a > 65520 && divisor > 0) {
      a >>= 3;
      --divisor;
    }
    if (a > 0) factor = static_cast<uint8_t>(256 - std::min<uint32_t>(a, 255));
    // Fallback well-known exact pairs for common console rates
    switch (baud) {
      case 9600:   divisor = 0x02; factor = 0xB2; break;
      case 19200:  divisor = 0x02; factor = 0xD9; break;
      case 38400:  divisor = 0x03; factor = 0x64; break;
      case 57600:  divisor = 0x03; factor = 0x98; break;
      case 115200: divisor = 0x03; factor = 0xCC; break;
      case 230400: divisor = 0x03; factor = 0xE6; break;
      case 460800: divisor = 0x03; factor = 0xF3; break;
      case 921600: divisor = 0x07; factor = 0xF3; break;
      default: break;
    }
  }
  out_divisor_val = static_cast<uint16_t>((static_cast<uint16_t>(factor) << 8) | (divisor | 0x80));
  out_lcr = 0x00C3;  // enable RX/TX + 8N1
}

bool apply_vcp_line_coding(UsbVcpSlot* s, uint32_t baud, uint8_t data_bits, char parity, uint8_t stop_bits, bool hw_flow) {
  if (!s || !s->in_use || s->closing) return false;

  uint8_t stop_code = (stop_bits == 2) ? 2 : 0;
  uint8_t par_code = (parity == 'O') ? 1 : (parity == 'E') ? 2 : 0;

  switch (s->chip) {
    case VcpChipType::CdcAcm:
    case VcpChipType::Pl2303: {
      if (s->chip == VcpChipType::Pl2303) {
        // Basic PL2303 vendor init on first configure
        submit_ctrl_sync(s, 0x40, 0x01, 0x0404, 0x0000, nullptr, 0);
      }
      uint8_t coding[7];
      coding[0] = static_cast<uint8_t>(baud & 0xFF);
      coding[1] = static_cast<uint8_t>((baud >> 8) & 0xFF);
      coding[2] = static_cast<uint8_t>((baud >> 16) & 0xFF);
      coding[3] = static_cast<uint8_t>((baud >> 24) & 0xFF);
      coding[4] = stop_code;
      coding[5] = par_code;
      coding[6] = data_bits;
      bool ok = submit_ctrl_sync(s, 0x21, 0x20, 0, s->comm_itf, coding, 7);
      ok &= submit_ctrl_sync(s, 0x21, 0x22, 0x0003, s->comm_itf, nullptr, 0);  // DTR+RTS
      return ok;
    }
    case VcpChipType::Ftdi: {
      uint16_t ftdi_idx = static_cast<uint16_t>(s->data_itf + 1);
      submit_ctrl_sync(s, 0x40, 0x00, 0x0000, ftdi_idx, nullptr, 0);  // Reset
      uint16_t idx_hi = 0;
      uint16_t div = ftdi_baud_divisor(baud, idx_hi);
      uint16_t wIndex = static_cast<uint16_t>((idx_hi << 8) | (ftdi_idx & 0xFF));
      bool ok = submit_ctrl_sync(s, 0x40, 0x03, div, wIndex, nullptr, 0);
      uint16_t lcr = static_cast<uint16_t>(data_bits | (par_code << 8) | ((stop_bits == 2 ? 2 : 0) << 11));
      ok &= submit_ctrl_sync(s, 0x40, 0x04, lcr, ftdi_idx, nullptr, 0);
      ok &= submit_ctrl_sync(s, 0x40, 0x01, 0x0303, ftdi_idx, nullptr, 0);  // DTR+RTS
      if (hw_flow) {
        submit_ctrl_sync(s, 0x40, 0x02, 0x0000, static_cast<uint16_t>(0x0100 | ftdi_idx), nullptr, 0);
      }
      return ok;
    }
    case VcpChipType::Cp210x: {
      bool ok = submit_ctrl_sync(s, 0x41, 0x00, 0x0001, s->data_itf, nullptr, 0);  // IFC_ENABLE
      uint8_t b4[4] = {
        static_cast<uint8_t>(baud & 0xFF),
        static_cast<uint8_t>((baud >> 8) & 0xFF),
        static_cast<uint8_t>((baud >> 16) & 0xFF),
        static_cast<uint8_t>((baud >> 24) & 0xFF),
      };
      ok &= submit_ctrl_sync(s, 0x41, 0x1E, 0, s->data_itf, b4, 4);  // SET_BAUDRATE
      uint16_t lctl = static_cast<uint16_t>((data_bits << 8) | (par_code << 4) | (stop_bits == 2 ? 2 : 0));
      ok &= submit_ctrl_sync(s, 0x41, 0x03, lctl, s->data_itf, nullptr, 0);
      ok &= submit_ctrl_sync(s, 0x41, 0x07, 0x0303, s->data_itf, nullptr, 0);  // DTR+RTS
      return ok;
    }
    case VcpChipType::Ch34x: {
      submit_ctrl_sync(s, 0x40, 0xA1, 0, 0, nullptr, 0);
      uint16_t div_val = 0, lcr = 0;
      ch34x_calc_baud(baud, div_val, lcr);
      bool ok = submit_ctrl_sync(s, 0x40, 0x9A, 0x1312, div_val, nullptr, 0);
      ok &= submit_ctrl_sync(s, 0x40, 0x9A, 0x0F2C, 0x0004, nullptr, 0);
      ok &= submit_ctrl_sync(s, 0x40, 0x9A, 0x2518, lcr, nullptr, 0);
      ok &= submit_ctrl_sync(s, 0x40, 0xA4, static_cast<uint16_t>(~((1 << 5) | (1 << 6))), 0, nullptr, 0);
      return ok;
    }
  }
  return false;
}

bool send_vcp_break(UsbVcpSlot* s, uint32_t duration_ms) {
  if (!s || !s->in_use || s->closing) return false;
  switch (s->chip) {
    case VcpChipType::CdcAcm:
    case VcpChipType::Pl2303: {
      uint16_t ms = static_cast<uint16_t>(std::min<uint32_t>(duration_ms, 3000));
      return submit_ctrl_sync(s, 0x21, 0x23, ms, s->comm_itf, nullptr, 0);
    }
    case VcpChipType::Ftdi: {
      uint16_t ftdi_idx = static_cast<uint16_t>(s->data_itf + 1);
      uint8_t par_code = (s->parity == 'O') ? 1 : (s->parity == 'E') ? 2 : 0;
      uint16_t base_lcr = static_cast<uint16_t>(s->data_bits | (par_code << 8) | ((s->stop_bits == 2 ? 2 : 0) << 11));
      submit_ctrl_sync(s, 0x40, 0x04, base_lcr | 0x4000U, ftdi_idx, nullptr, 0);
      vTaskDelay(pdMS_TO_TICKS(duration_ms));
      return submit_ctrl_sync(s, 0x40, 0x04, base_lcr, ftdi_idx, nullptr, 0);
    }
    case VcpChipType::Cp210x: {
      submit_ctrl_sync(s, 0x41, 0x05, 1, s->data_itf, nullptr, 0);
      vTaskDelay(pdMS_TO_TICKS(duration_ms));
      return submit_ctrl_sync(s, 0x41, 0x05, 0, s->data_itf, nullptr, 0);
    }
    case VcpChipType::Ch34x: {
      submit_ctrl_sync(s, 0x40, 0x9A, 0x0505, 0x00FE, nullptr, 0);
      vTaskDelay(pdMS_TO_TICKS(duration_ms));
      return submit_ctrl_sync(s, 0x40, 0x9A, 0x0505, 0x00FF, nullptr, 0);
    }
  }
  return false;
}

void usb_in_cb(usb_transfer_t* xfer) {
  auto* s = static_cast<UsbVcpSlot*>(xfer->context);
  if (!s->closing && xfer->status == USB_TRANSFER_STATUS_COMPLETED && xfer->actual_num_bytes > 0 && g_host.mux) {
    if (s->chip == VcpChipType::Ftdi) {
      // FTDI prepends 2 modem/line status bytes at the start of every MPS (<=64B) USB packet
      int off = 0;
      uint16_t step = s->ep_in_mps > 2 ? s->ep_in_mps : 64;
      while (off < xfer->actual_num_bytes) {
        int pkt_len = std::min<int>(step, xfer->actual_num_bytes - off);
        if (pkt_len > 2) {
          g_host.mux->ingest_rx(s->path, xfer->data_buffer + off + 2, static_cast<size_t>(pkt_len - 2));
        }
        off += pkt_len;
      }
    } else {
      g_host.mux->ingest_rx(s->path, xfer->data_buffer, static_cast<size_t>(xfer->actual_num_bytes));
    }
  }

  if (!s->closing && xfer->status != USB_TRANSFER_STATUS_CANCELED && xfer->status != USB_TRANSFER_STATUS_NO_DEVICE &&
      usb_host_transfer_submit(xfer) == ESP_OK) {
    return;
  }
  s->in_busy = false;
}

bool UsbVcpPortBackend::set_params(uint32_t baud, uint8_t data_bits, char parity, uint8_t stop_bits, bool hw_flow) {
  if (!slot_ || !slot_->in_use) return false;
  std::lock_guard<std::mutex> lk(slot_->settings_mu);
  if (!apply_vcp_line_coding(slot_, baud, data_bits, parity, stop_bits, hw_flow)) return false;
  slot_->baud = baud;
  slot_->data_bits = data_bits;
  slot_->parity = parity;
  slot_->stop_bits = stop_bits;
  return true;
}

size_t UsbVcpPortBackend::write_bytes(const uint8_t* data, size_t len) {
  if (!slot_ || !slot_->in_use || !data || len == 0) return 0;
  std::lock_guard<std::mutex> lk(slot_->write_mu);
  size_t total = 0;
  while (total < len && !slot_->closing) {
    const size_t chunk = std::min<size_t>(len - total, slot_->out_xfer->data_buffer_size);
    // A slow line takes its time: 11 bits a character, and as long again as a reserve.
    const uint32_t patience_ms = 500 + chunk * 22000 / std::max<uint32_t>(slot_->baud, 300);
    if (slot_->out_busy) {  // an earlier piece is still on its way; its buffer is not ours yet
      if (xSemaphoreTake(slot_->out_done_sem, pdMS_TO_TICKS(patience_ms)) != pdTRUE || slot_->out_busy) break;
    }
    std::memcpy(slot_->out_xfer->data_buffer, data + total, chunk);
    slot_->out_xfer->num_bytes = static_cast<int>(chunk);
    xSemaphoreTake(slot_->out_done_sem, 0);
    slot_->out_busy = true;
    if (usb_host_transfer_submit(slot_->out_xfer) != ESP_OK) {
      slot_->out_busy = false;
      break;
    }
    if (xSemaphoreTake(slot_->out_done_sem, pdMS_TO_TICKS(patience_ms)) != pdTRUE) break;
    if (slot_->out_xfer->status != USB_TRANSFER_STATUS_COMPLETED) break;
    total += chunk;
  }
  return total;
}

bool UsbVcpPortBackend::send_break(uint32_t duration_ms) {
  if (!slot_ || !slot_->in_use) return false;
  std::lock_guard<std::mutex> lk(slot_->settings_mu);
  return send_vcp_break(slot_, duration_ms);
}

size_t UsbVcpPortBackend::poll_rx(uint8_t*, size_t, uint32_t* framing_errors_out) {
  if (framing_errors_out) *framing_errors_out = 0;
  return 0;  // RX delivered asynchronously via usb_in_cb -> SerialMux::ingest_rx
}

bool UsbVcpPortBackend::is_online() const {
  return slot_ && slot_->in_use && !slot_->closing;
}

int alloc_vcp_slot_idx() {
  for (int i = 0; i < kMaxUsbVcpPorts; ++i) {
    if (!g_host.slots[i].in_use) return i;
  }
  return -1;
}

// In usb_plug_task. The order matters: first every waiting write ends, then nobody uses the port any
// more, then the USB library gives the transfers back, and only then is anything freed.
void close_vcp_device(usb_device_handle_t dev_hdl) {
  std::vector<UsbVcpSlot*> matching;
  {
    std::lock_guard<std::mutex> lk(g_host.mu);
    for (UsbVcpSlot& s : g_host.slots) {
      if (!s.in_use || s.dev_hdl != dev_hdl) continue;
      s.closing = true;
      matching.push_back(&s);
    }
  }
  if (matching.empty()) return;
  for (UsbVcpSlot* s : matching) {
    for (const uint8_t ep : {s->ep_in, s->ep_out}) {
      usb_host_endpoint_halt(dev_hdl, ep);
      usb_host_endpoint_flush(dev_hdl, ep);  // the callbacks follow in usb_host_client_task
    }
    if (g_host.mux) g_host.mux->unregister_port(s->path);
    for (int i = 0; i < 200 && (s->in_busy || s->out_busy); i++) vTaskDelay(pdMS_TO_TICKS(10));
    usb_host_interface_release(g_host.client_hdl, dev_hdl, s->data_itf);
    if (s->in_busy || s->out_busy) {  // never seen; a small leak is better than a write into freed memory
      Serial.printf("WLC_USB %s: a transfer did not come back\n", s->path.c_str());
      continue;                       // the slot stays taken as well
    }
    usb_host_transfer_free(s->in_xfer);
    usb_host_transfer_free(s->out_xfer);
    vSemaphoreDelete(s->out_done_sem);
    delete s->backend;
    std::lock_guard<std::mutex> lk(g_host.mu);
    s->clear();
  }
  usb_host_device_close(g_host.client_hdl, dev_hdl);
}

void probe_and_attach_device(uint8_t dev_addr) {
  usb_device_handle_t dev_hdl = nullptr;
  if (usb_host_device_open(g_host.client_hdl, dev_addr, &dev_hdl) != ESP_OK) return;

  const usb_device_desc_t* ddesc = nullptr;
  const usb_config_desc_t* cdesc = nullptr;
  if (usb_host_get_device_descriptor(dev_hdl, &ddesc) != ESP_OK ||
      usb_host_get_active_config_descriptor(dev_hdl, &cdesc) != ESP_OK ||
      !ddesc || !cdesc) {
    usb_host_device_close(g_host.client_hdl, dev_hdl);
    return;
  }

  // Skip hubs directly (USB Host library manages hubs transparently when CONFIG_USB_HOST_HUBS_SUPPORTED=y)
  if (ddesc->bDeviceClass == USB_CLASS_HUB) {
    usb_host_device_close(g_host.client_hdl, dev_hdl);
    return;
  }

  uint16_t vid = ddesc->idVendor;
  bool attached_any = false;
  int offset = 0;
  uint8_t last_comm_itf = 0;
  bool saw_comm_itf = false;

  while (offset < cdesc->wTotalLength) {
    const usb_standard_desc_t* std_d = usb_parse_next_descriptor(
        reinterpret_cast<const usb_standard_desc_t*>(cdesc), cdesc->wTotalLength, &offset);
    if (!std_d) break;
    if (std_d->bDescriptorType != USB_B_DESCRIPTOR_TYPE_INTERFACE) continue;

    const auto* idesc = reinterpret_cast<const usb_intf_desc_t*>(std_d);
    if (idesc->bAlternateSetting != 0) continue;

    if (idesc->bInterfaceClass == USB_CLASS_COMM && idesc->bInterfaceSubClass == 0x02) {
      last_comm_itf = idesc->bInterfaceNumber;
      saw_comm_itf = true;
      continue;  // Intentionally do NOT claim Comm interrupt EP to save DWC2 host channels!
    }

    bool is_cdc_data = (idesc->bInterfaceClass == USB_CLASS_CDC_DATA && saw_comm_itf);
    bool is_vendor_vcp = (vid == 0x0403 || vid == 0x10C4 || vid == 0x1A86 || vid == 0x067B) &&
                         (idesc->bInterfaceClass == USB_CLASS_VENDOR_SPEC || idesc->bInterfaceClass == 0xFF);

    if (!is_cdc_data && !is_vendor_vcp) continue;

    uint8_t ep_in = 0, ep_out = 0;
    uint16_t ep_in_mps = 64, ep_out_mps = 64;
    for (int e = 0; e < idesc->bNumEndpoints; ++e) {
      int ep_off = offset;
      const usb_ep_desc_t* ep = usb_parse_endpoint_descriptor_by_index(idesc, e, cdesc->wTotalLength, &ep_off);
      if (!ep) continue;
      if (USB_EP_DESC_GET_XFERTYPE(ep) != USB_BM_ATTRIBUTES_XFER_BULK) continue;
      if (USB_EP_DESC_GET_EP_DIR(ep)) {
        ep_in = ep->bEndpointAddress;
        ep_in_mps = std::max<uint16_t>(16, USB_EP_DESC_GET_MPS(ep));
      } else {
        ep_out = ep->bEndpointAddress;
        ep_out_mps = std::max<uint16_t>(16, USB_EP_DESC_GET_MPS(ep));
      }
    }
    if (ep_in == 0 || ep_out == 0) continue;

    // Claim ONLY the Bulk IN+OUT data interface (2 host pipes per VCP port)
    esp_err_t claim_err = usb_host_interface_claim(g_host.client_hdl, dev_hdl, idesc->bInterfaceNumber, 0);
    if (claim_err != ESP_OK) {
      if (g_host.rpc && (claim_err == ESP_ERR_NO_MEM || claim_err == ESP_ERR_INVALID_STATE)) {
        g_host.rpc->set_usb_pipe_limit_reached(true);
      }
      continue;
    }

    int idx = -1;
    {
      std::lock_guard<std::mutex> lk(g_host.mu);
      idx = alloc_vcp_slot_idx();
      if (idx >= 0) {
        g_host.slots[idx].in_use = true;
        g_host.slots[idx].dev_hdl = dev_hdl;
      }
    }
    if (idx < 0) {
      usb_host_interface_release(g_host.client_hdl, dev_hdl, idesc->bInterfaceNumber);
      break;
    }

    UsbVcpSlot& s = g_host.slots[idx];
    s.path = "/dev/ttyUSB" + std::to_string(idx);
    s.dev_addr = dev_addr;
    s.comm_itf = is_cdc_data ? last_comm_itf : idesc->bInterfaceNumber;
    s.data_itf = idesc->bInterfaceNumber;
    s.ep_in = ep_in;
    s.ep_out = ep_out;
    s.ep_in_mps = ep_in_mps;
    if (is_cdc_data) s.chip = VcpChipType::CdcAcm;
    else if (vid == 0x0403) s.chip = VcpChipType::Ftdi;
    else if (vid == 0x10C4) s.chip = VcpChipType::Cp210x;
    else if (vid == 0x1A86) s.chip = VcpChipType::Ch34x;
    else s.chip = VcpChipType::Pl2303;

    s.out_done_sem = xSemaphoreCreateBinary();
    esp_err_t a1 = usb_host_transfer_alloc(ep_in_mps, 0, &s.in_xfer);
    esp_err_t a2 = usb_host_transfer_alloc(std::max<uint16_t>(ep_out_mps, 256), 0, &s.out_xfer);
    if (a1 != ESP_OK || a2 != ESP_OK || !s.in_xfer || !s.out_xfer || !s.out_done_sem) {
      if (s.in_xfer) usb_host_transfer_free(s.in_xfer);
      if (s.out_xfer) usb_host_transfer_free(s.out_xfer);
      if (s.out_done_sem) vSemaphoreDelete(s.out_done_sem);
      usb_host_interface_release(g_host.client_hdl, dev_hdl, idesc->bInterfaceNumber);
      std::lock_guard<std::mutex> lk(g_host.mu);
      s.clear();
      continue;
    }

    s.in_xfer->device_handle = dev_hdl;
    s.in_xfer->bEndpointAddress = ep_in;
    s.in_xfer->num_bytes = ep_in_mps;
    s.in_xfer->callback = usb_in_cb;
    s.in_xfer->context = &s;

    s.out_xfer->device_handle = dev_hdl;
    s.out_xfer->bEndpointAddress = ep_out;
    s.out_xfer->callback = usb_out_cb;
    s.out_xfer->context = &s;

    apply_vcp_line_coding(&s, s.baud, s.data_bits, s.parity, s.stop_bits, false);
    s.backend = new UsbVcpPortBackend(&s);

    const char* chip_name =
        (s.chip == VcpChipType::Ftdi) ? "USB-VCP FTDI" :
        (s.chip == VcpChipType::Cp210x) ? "USB-VCP CP210x" :
        (s.chip == VcpChipType::Ch34x) ? "USB-VCP CH34x" :
        (s.chip == VcpChipType::Pl2303) ? "USB-VCP PL2303" : "USB-VCP CDC-ACM";

    if (g_host.mux) {
      SerialPortInfo pi;
      pi.path = s.path;
      pi.kind = "usb_vcp";
      pi.description = chip_name;
      pi.baud = s.baud;
      pi.online = true;
      g_host.mux->register_port(pi, s.backend);
    }

    s.in_busy = true;
    if (usb_host_transfer_submit(s.in_xfer) != ESP_OK) s.in_busy = false;
    attached_any = true;
    saw_comm_itf = false;
  }

  if (!attached_any) {
    usb_host_device_close(g_host.client_hdl, dev_hdl);
  }
}

// In usb_host_client_task, which also delivers every answer of a cable: so it only passes the news on.
void usb_host_client_cb(const usb_host_client_event_msg_t* event_msg, void*) {
  UsbPlugEvent e{};
  if (event_msg->event == USB_HOST_CLIENT_EVENT_NEW_DEV) {
    e.new_addr = event_msg->new_dev.address;
  } else if (event_msg->event == USB_HOST_CLIENT_EVENT_DEV_GONE) {
    e.gone = event_msg->dev_gone.dev_hdl;
    for (UsbVcpSlot& s : g_host.slots) if (s.in_use && s.dev_hdl == e.gone) s.closing = true;
  } else {
    return;
  }
  xQueueSend(g_host.plug_events, &e, 0);
}

void usb_plug_task(void*) {
  UsbPlugEvent e;
  while (g_host.running) {
    if (xQueueReceive(g_host.plug_events, &e, pdMS_TO_TICKS(500)) != pdTRUE) continue;
    if (e.new_addr) probe_and_attach_device(e.new_addr);
    else close_vcp_device(e.gone);
  }
  vTaskDelete(nullptr);
}

void usb_host_lib_task(void*) {
  while (g_host.running) {
    uint32_t flags = 0;
    usb_host_lib_handle_events(pdMS_TO_TICKS(100), &flags);
  }
  vTaskDelete(nullptr);
}

void usb_host_client_task(void*) {
  while (g_host.running) {
    usb_host_client_handle_events(g_host.client_hdl, pdMS_TO_TICKS(100));
  }
  vTaskDelete(nullptr);
}

// =========================================================================
// Mode 2: TinyUSB Composite CDC-NCM (198.18.42.1/24) + CDC-ACM Serial
// =========================================================================

struct NcmState {
  bool enabled = false;
  bool usb_mounted = false;
  bool link_up = false;
  esp_netif_t* netif = nullptr;
  esp_netif_driver_base_t driver_base{};
  char mac_str[13]{};
};

NcmState g_ncm;
bool g_usb_is_device = false;  // the USB host has an interrupt of its own, which needs no help
USBCDC* g_usb_cdc = nullptr;
USBHIDKeyboard* g_usb_hid = nullptr;
std::string g_cdc_line_buf;

// Packets come from any task, but TinyUSB may only be called in its own. So they wait here, and the USB
// task sends them. A full queue is told to lwIP, which sends TCP again later.
struct NcmPacket { uint8_t* data; uint16_t len; };
constexpr int kNcmQueue = 24;
QueueHandle_t g_ncm_out = nullptr;
esp_timer_handle_t g_ncm_retry = nullptr;
std::atomic<bool> g_ncm_send_wanted{false};

void ncm_send_in_usb_task(void*) {
  g_ncm_send_wanted = false;
  NcmPacket p;
  while (xQueuePeek(g_ncm_out, &p, 0) == pdTRUE) {
    if (g_ncm.usb_mounted && g_ncm.link_up) {
      if (!tud_network_can_xmit(p.len)) {  // the USB buffers are full: again in a millisecond
        esp_timer_start_once(g_ncm_retry, 1000);
        return;
      }
      tud_network_xmit(p.data, p.len);  // copies it
    }
    xQueueReceive(g_ncm_out, &p, 0);
    free(p.data);
  }
}

void ncm_want_send(void* = nullptr) {
  if (!g_ncm_send_wanted.exchange(true)) usbd_defer_func(ncm_send_in_usb_task, nullptr, false);
}

void ncm_tell_link(bool up) {
  usbd_defer_func([](void* up) { tud_network_link_state(0, up != nullptr); }, reinterpret_cast<void*>(static_cast<uintptr_t>(up)), false);
}

esp_err_t ncm_netif_transmit(void*, void* buffer, size_t len) {
  if (!g_ncm.usb_mounted || !g_ncm.link_up || !g_ncm_out || len == 0 || len > CFG_TUD_NET_MTU) {
    return ESP_FAIL;
  }
  NcmPacket p{static_cast<uint8_t*>(malloc(len)), static_cast<uint16_t>(len)};
  if (!p.data) return ESP_ERR_NO_MEM;
  std::memcpy(p.data, buffer, len);
  if (xQueueSend(g_ncm_out, &p, 0) != pdTRUE) {
    free(p.data);
    ncm_want_send();
    return ESP_ERR_NO_MEM;
  }
  ncm_want_send();
  return ESP_OK;
}

void ncm_netif_free_rx(void*, void* buffer) {
  free(buffer);
}

esp_err_t ncm_post_attach(esp_netif_t* netif, esp_netif_iodriver_handle h) {
  auto* base = static_cast<esp_netif_driver_base_t*>(h);
  base->netif = netif;
  esp_netif_driver_ifconfig_t drv_cfg{};
  drv_cfg.handle = h;
  drv_cfg.transmit = ncm_netif_transmit;
  drv_cfg.driver_free_rx_buffer = ncm_netif_free_rx;
  return esp_netif_set_driver_config(netif, &drv_cfg);
}

uint16_t load_ncm_descriptor(uint8_t* dst, uint8_t* itf) {
  uint8_t str_desc = tinyusb_add_string_descriptor("WLAN Commander USB network");
  uint8_t mac_str_idx = tinyusb_add_string_descriptor(g_ncm.mac_str);
  uint8_t ep_notif = static_cast<uint8_t>(0x80 | tinyusb_get_free_in_endpoint());
  uint8_t ep_in = static_cast<uint8_t>(0x80 | tinyusb_get_free_in_endpoint());
  uint8_t ep_out = tinyusb_get_free_out_endpoint();

  uint8_t desc[TUD_CDC_NCM_DESC_LEN] = {
    TUD_CDC_NCM_DESCRIPTOR(*itf, str_desc, mac_str_idx,
                           ep_notif, 64, ep_out, ep_in, CFG_TUD_ENDPOINT_SIZE,
                           CFG_TUD_NET_MTU, 10, NCM_NETWORK_CAPS_NONE)
  };
  *itf += 2;
  std::memcpy(dst, desc, TUD_CDC_NCM_DESC_LEN);
  return TUD_CDC_NCM_DESC_LEN;
}

void init_ncm_netif() {
  if (g_ncm.netif) return;
  g_ncm_out = xQueueCreate(kNcmQueue, sizeof(NcmPacket));
  esp_timer_create_args_t retry{};
  retry.callback = ncm_want_send;
  retry.name = "wlc_ncm";
  esp_timer_create(&retry, &g_ncm_retry);

  uint8_t dev_mac[6]{};
  esp_efuse_mac_get_default(dev_mac);
  dev_mac[0] = (dev_mac[0] & 0xFE) | 0x02;  // Locally administered unicast
  std::memcpy(tud_network_mac_address, dev_mac, 6);

  // Host interface MAC string differs from device MAC by LSB to prevent ARP MAC collision
  uint8_t host_mac[6];
  std::memcpy(host_mac, dev_mac, 6);
  host_mac[5] ^= 0x01;
  std::snprintf(g_ncm.mac_str, sizeof(g_ncm.mac_str),
                "%02X%02X%02X%02X%02X%02X",
                host_mac[0], host_mac[1], host_mac[2], host_mac[3], host_mac[4], host_mac[5]);

  esp_netif_ip_info_t ip_info{};
  esp_netif_set_ip4_addr(&ip_info.ip, 198, 18, 42, 1);
  esp_netif_set_ip4_addr(&ip_info.gw, 198, 18, 42, 1);
  esp_netif_set_ip4_addr(&ip_info.netmask, 255, 255, 255, 0);

  esp_netif_inherent_config_t base_cfg = ESP_NETIF_INHERENT_DEFAULT_ETH();
  base_cfg.flags = static_cast<esp_netif_flags_t>(
      ESP_NETIF_DHCP_SERVER | ESP_NETIF_FLAG_AUTOUP | ESP_NETIF_FLAG_GARP);
  base_cfg.ip_info = &ip_info;
  base_cfg.if_key = "WLC_NCM";
  base_cfg.if_desc = "usb_ncm";
  base_cfg.route_prio = 60;
  std::memcpy(base_cfg.mac, dev_mac, 6);

  esp_netif_config_t cfg{};
  cfg.base = &base_cfg;
  cfg.driver = nullptr;
  cfg.stack = ESP_NETIF_NETSTACK_DEFAULT_ETH;

  g_ncm.netif = esp_netif_new(&cfg);
  if (!g_ncm.netif) return;

  g_ncm.driver_base.post_attach = ncm_post_attach;
  esp_netif_attach(g_ncm.netif, &g_ncm.driver_base);
  esp_netif_set_mac(g_ncm.netif, dev_mac);
  esp_netif_action_start(g_ncm.netif, nullptr, 0, nullptr);
  esp_netif_action_connected(g_ncm.netif, nullptr, 0, nullptr);

  // Configure DHCP lease pool 198.18.42.2 .. 198.18.42.10
  esp_netif_dhcps_stop(g_ncm.netif);
  dhcps_lease_t lease{};
  lease.enable = true;
  IP4_ADDR(&lease.start_ip, 198, 18, 42, 2);
  IP4_ADDR(&lease.end_ip, 198, 18, 42, 10);
  esp_netif_dhcps_option(g_ncm.netif, ESP_NETIF_OP_SET, ESP_NETIF_REQUESTED_IP_ADDRESS, &lease, sizeof(lease));
  esp_netif_dhcps_start(g_ncm.netif);
}

void on_usb_device_event(void*, esp_event_base_t, int32_t event_id, void*) {
  if (event_id == ARDUINO_USB_STARTED_EVENT) {
    g_ncm.usb_mounted = true;
  } else if (event_id == ARDUINO_USB_STOPPED_EVENT) {
    g_ncm.usb_mounted = false;
    g_ncm.link_up = false;
    if (g_ncm.enabled) ncm_tell_link(false);
  }
}

}  // namespace

// TinyUSB CDC-NCM callbacks & required MAC storage (override weak symbols in esp32-hal-tinyusb.c)
extern "C" {

uint8_t tud_network_mac_address[6] = {0x02, 0x57, 0x4C, 0x43, 0x00, 0x01};

// iOS DHCP link-state race fix: report link DOWN until esp_netif + DHCPS are started!
bool tud_network_default_link_state_cb(void) {
  return false;
}

void tud_network_init_cb(void) {}

uint16_t tud_network_xmit_cb(uint8_t* dst, void* ref, uint16_t arg) {
  if (!ref || arg == 0) return 0;
  std::memcpy(dst, ref, arg);
  return arg;
}

// Windows 11 fix (KB5124008, Sept 2026): usbncm.sys now rejects NTB parameters whose
// wNdbInDivisor / wNdbOutDivisor are below 4 or not a power of 2, and stops the adapter with
// Code 10. The TinyUSB 0.21 in the ESP32 core sends 1 for both from a const table in its
// precompiled library. The S3 builds link with -Wl,--wrap=tud_control_xfer, so the NCM
// driver's reply to GET_NTB_PARAMETERS passes through here and goes out with both set to 4,
// the same values as upstream TinyUSB PR #3914. Every other control transfer is passed on.
bool __real_tud_control_xfer(uint8_t rhport, tusb_control_request_t const* request, void* buffer, uint16_t len);

bool __wrap_tud_control_xfer(uint8_t rhport, tusb_control_request_t const* request, void* buffer, uint16_t len) {
  constexpr uint8_t kNcmGetNtbParameters = 0x80;
  constexpr uint16_t kNtbParametersLen = 28;
  constexpr size_t kInDivisorOffset = 8;
  constexpr size_t kOutDivisorOffset = 20;
  if (request && buffer && len == kNtbParametersLen &&
      request->bmRequestType_bit.type == TUSB_REQ_TYPE_CLASS &&
      request->bmRequestType_bit.recipient == TUSB_REQ_RCPT_INTERFACE &&
      request->bmRequestType_bit.direction == TUSB_DIR_IN &&
      request->bRequest == kNcmGetNtbParameters &&
      static_cast<const uint8_t*>(buffer)[0] == kNtbParametersLen) {  // wLength field of the table
    // static: the data stage reads this buffer after we return
    alignas(4) static uint8_t patched[kNtbParametersLen];
    std::memcpy(patched, buffer, kNtbParametersLen);
    patched[kInDivisorOffset] = 4;
    patched[kInDivisorOffset + 1] = 0;
    patched[kOutDivisorOffset] = 4;
    patched[kOutDivisorOffset + 1] = 0;
    return __real_tud_control_xfer(rhport, request, patched, len);
  }
  return __real_tud_control_xfer(rhport, request, buffer, len);
}

// USB network fix: the interrupt of the TinyUSB in the ESP32 core changes the register DIEPEMPMSK (and
// others) without the lock that dcd_edpt_xfer() holds on the other core. When both do it at the same
// moment, the bit that keeps a transfer going is lost: the transfer never ends, and nothing is sent
// over that endpoint until a restart. Upstream repaired it in PR #4013 (2026-09-28). Until the core
// has it, the S3 builds link with -Wl,--wrap=esp_intr_alloc, and the USB interrupt runs with the lock.
esp_err_t __real_esp_intr_alloc(int source, int flags, intr_handler_t handler, void* arg, intr_handle_t* handle);

static intr_handler_t g_usb_isr = nullptr;

static void usb_isr_with_lock(void* arg) {
  usbd_spin_lock(true);
  g_usb_isr(arg);
  usbd_spin_unlock(true);
}

esp_err_t __wrap_esp_intr_alloc(int source, int flags, intr_handler_t handler, void* arg, intr_handle_t* handle) {
  if (source == ETS_USB_INTR_SOURCE && g_usb_is_device && handler) {
    g_usb_isr = handler;
    handler = usb_isr_with_lock;
  }
  return __real_esp_intr_alloc(source, flags, handler, arg, handle);
}

// Always true: the packet is done with. False would mean "hand me the same one again".
bool tud_network_recv_cb(const uint8_t* src, uint16_t size) {
  void* copy = g_ncm.netif && src && size ? malloc(size) : nullptr;
  if (!copy) {  // dropped; TCP sends it again
    tud_network_recv_renew();
    return true;
  }
  std::memcpy(copy, src, size);
  esp_netif_receive(g_ncm.netif, copy, size, nullptr);  // frees the copy, also when it fails
  tud_network_recv_renew();
  return true;
}

}  // extern "C"

// A whole setup command must fit: the core keeps 256 characters by default and drops the rest
// while the main loop is busy.
constexpr size_t kCdcRxBufferBytes = 8192;

UsbSubsystemS3::~UsbSubsystemS3() = default;

bool UsbSubsystemS3::begin(const std::string& usb_role, SerialMux* mux, ControlRpc* rpc, UsbLineCallback on_cdc_line) {
  active_role_ = usb_role;
  on_cdc_line_ = std::move(on_cdc_line);

  if (usb_role == "otg_host_vcp") {
    g_host.mux = mux;
    g_host.rpc = rpc;
    g_host.running = true;
    g_host.plug_events = xQueueCreate(16, sizeof(UsbPlugEvent));

    usb_host_config_t host_cfg{};
    host_cfg.skip_phy_setup = false;
    host_cfg.intr_flags = ESP_INTR_FLAG_LEVEL1;
    if (usb_host_install(&host_cfg) != ESP_OK) {
      g_host.running = false;
      return false;
    }

    usb_host_client_config_t cli_cfg{};
    cli_cfg.is_synchronous = false;
    cli_cfg.max_num_event_msg = 8;
    cli_cfg.async.client_event_callback = usb_host_client_cb;
    cli_cfg.async.callback_arg = nullptr;
    if (usb_host_client_register(&cli_cfg, &g_host.client_hdl) != ESP_OK) {
      g_host.running = false;
      usb_host_uninstall();
      return false;
    }

    xTaskCreate(usb_host_lib_task, "wlc_usbh_lib", 4096, nullptr, 5, nullptr);
    xTaskCreate(usb_host_client_task, "wlc_usbh_cli", 6144, nullptr, 5, nullptr);
    xTaskCreate(usb_plug_task, "wlc_usbh_plug", 4096, nullptr, 4, nullptr);
    return true;
  }

  if (usb_role == "device_composite") {
    g_usb_is_device = true;
#if WLC_USB_NETWORK
    esp_netif_init();
    init_ncm_netif();

    g_ncm.enabled = true;
#endif
    g_usb_cdc = new USBCDC(0);
#if WLC_USB_NETWORK
    tinyusb_enable_interface(USB_INTERFACE_CUSTOM, TUD_CDC_NCM_DESC_LEN, load_ncm_descriptor);
#endif
    USB.productName("WLAN Commander Console");
    USB.manufacturerName("WLAN Geeks LLC");
    USB.onEvent(on_usb_device_event);
    USB.begin();
    g_usb_cdc->setRxBufferSize(kCdcRxBufferBytes);
    g_usb_cdc->begin(115200);
#if WLC_USB_NETWORK
    ncm_ip_ = "198.18.42.1";
#endif
    return true;
  }

  if (usb_role == "device_hid_kvm") {
    g_usb_is_device = true;
    g_usb_cdc = new USBCDC(0);
    g_usb_hid = new USBHIDKeyboard();
    g_usb_hid->begin();
    USB.productName("WLAN Commander Crash-Cart KVM");
    USB.manufacturerName("WLAN Geeks LLC");
    USB.begin();
    g_usb_cdc->setRxBufferSize(kCdcRxBufferBytes);
    g_usb_cdc->begin(115200);
    return true;
  }

  return false;
}

void UsbSubsystemS3::poll() {
  if (g_ncm.enabled && g_ncm.netif && !g_ncm.link_up && (g_ncm.usb_mounted || tud_mounted())) {
    // esp_netif + DHCPS are already running; now assert NCM link UP so iOS/macOS DHCP starts cleanly!
    vTaskDelay(pdMS_TO_TICKS(150));
    ncm_tell_link(true);
    g_ncm.link_up = true;
    ncm_link_up_ = true;
  }
  // The USB task's list of things to do can be full, and then the wish to send is lost: ask again.
  static uint32_t asked_ms = 0;
  if (g_ncm_out && millis() - asked_ms >= 250) {
    asked_ms = millis();
    if (uxQueueMessagesWaiting(g_ncm_out) > 0) {
      g_ncm_send_wanted = false;
      ncm_want_send();
    }
  }

  if (g_usb_cdc && g_usb_cdc->available() > 0 && on_cdc_line_) {
    while (g_usb_cdc->available() > 0) {
      int ch = g_usb_cdc->read();
      if (ch < 0) break;
      if (ch == '\r') continue;
      if (ch == '\n') {
        if (!g_cdc_line_buf.empty()) {
          std::string line = std::move(g_cdc_line_buf);
          g_cdc_line_buf.clear();
          on_cdc_line_(line, [](const std::string& resp) {
            if (g_usb_cdc) {
              g_usb_cdc->print(resp.c_str());
              g_usb_cdc->print("\n");
            }
          });
        }
      } else if (g_cdc_line_buf.size() < 8192) {
        g_cdc_line_buf.push_back(static_cast<char>(ch));
      }
    }
  }
}

bool UsbSubsystemS3::hid_type(const std::string& text, bool send_enter) {
  if (!g_usb_hid || active_role_ != "device_hid_kvm") return false;
  for (char c : text) {
    if (c == '\n') {
      g_usb_hid->write(KEY_RETURN);
    } else if (c == '\t') {
      g_usb_hid->write(KEY_TAB);
    } else {
      g_usb_hid->write(static_cast<uint8_t>(c));
    }
    vTaskDelay(pdMS_TO_TICKS(6));
  }
  if (send_enter) {
    g_usb_hid->write(KEY_RETURN);
  }
  return true;
}

void usb_cdc_log(const char* line) {
  if (g_usb_cdc && line) {
    g_usb_cdc->print(line);
  }
}

}  // namespace wlc

#else  // !CONFIG_IDF_TARGET_ESP32S3

namespace wlc {

UsbSubsystemS3::~UsbSubsystemS3() = default;
bool UsbSubsystemS3::begin(const std::string&, SerialMux*, ControlRpc*, UsbLineCallback) { return false; }
void UsbSubsystemS3::poll() {}
bool UsbSubsystemS3::hid_type(const std::string&, bool) { return false; }
void usb_cdc_log(const char*) {}

}  // namespace wlc

#endif
