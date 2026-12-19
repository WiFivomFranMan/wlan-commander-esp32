# WLAN Commander Admin & Console Sensor (`wlc_admin_console`)

MIT-licensed embedded Out-of-Band (OOB) serial console server, USB-C multi-cable multiplexer, BLE 5.0 / Wi-Fi / 802.1X / ESP-NOW mesh bridge, and crash-cart KVM firmware for **ESP32-S3 (N16R8 16 MB + OPI PSRAM)** and **ESP32-C5**.

## Security & Operational Model

- **RF-Silent Unprovisioned Boot:** Unprovisioned boards keep Wi-Fi completely OFF (no open SoftAP, no unauthenticated SSH/HTTP sockets). Only physical USB control (`WLCINFO?` / `WLC_CTL`) and authenticated BLE handshake discovery run until provisioned.
- **Dual-Tier Auth (`security_tier`):**
  - `high_permanent`: `ssh-ed25519` public-key auth only (SSHv2 & BLE X25519+Ed25519), password auth disabled, web console disabled.
  - `gobag_rescue`: `ssh-ed25519` keys + salted `PBKDF2-HMAC-SHA256` `admin` password + optional rotatable `smarthands` PIN/password + self-contained offline Web Rescue Terminal (no external assets/CDN, `HttpOnly`/`SameSite=Strict` random session cookie + `X-WLC-CSRF` header + rate-limiting backoff).
- **Transactional 90-Second `Commit-Confirm`:** `stage_config` persists `cfg_candidate` with a random token and 90 s timer alongside `cfg_known_good`. Missing `confirm_config` within 90 s (or across an unexpected reboot) automatically rolls back to `cfg_known_good`.
- **Anti-Theft 10-Second `BOOT` Physical Wipe:** Holding `BOOT` (`GPIO 0` on ESP32-S3, `GPIO 28` on ESP32-C5) for 10 seconds cryptographically overwrites and clears **both** NVS credentials/keys **and** the `LittleFS` Black-Box Flight Recorder log before rebooting. Short press (< 2.5 s) opens a 60 s physical USB re-provisioning window. **Power-up guard:** the button does nothing until it has read released for 200 ms. A pin already low when the firmware starts prints `WLC_BOOT_HELD_AT_POWERUP` and is never counted as a press, then `WLC_BOOT_ARMED` once it is released. `GPIO 0` is also the USB-serial auto-reset line: a host or a weak hub holding it low used to wipe the board again after every restart (2026-12-19). Implementation and tests: `wlc_boot_button.{h,cpp}`, `test_boot_button_power_up_guard`.

## Hardware Pinouts

### 1. ESP32-S3 (Hosyond / DevKitC-1 N16R8)

| Function | GPIO / Interface | Notes |
|---|---|---|
| Onboard RGB Locator LED | `GPIO 48` | WS2812 (`neopixelWrite`); `stealth_led` turns off except `identify` |
| Physical `BOOT` Button | `GPIO 0` | Active-low; <2.5s = 60s USB unlock, >=10s = NVS + Flight Log wipe |
| USB-UART0 (Bridge USB-C) | `TX=GPIO 43`, `RX=GPIO 44` | 115200 baud `WLCINFO?` / `WLC_CTL <json>` |
| Native USB-OTG (OTG USB-C) | `D-=GPIO 19`, `D+=GPIO 20` | `otg_host_vcp`, `device_composite` (CDC-NCM + CDC-ACM), or `device_hid_kvm` |
| `/dev/ttyS1` (MAX3232 #1) | `TX=GPIO 17`, `RX=GPIO 18` | Optional RTS=`GPIO 15`, CTS=`GPIO 16` when `uart1_hw_flow=true` |
| `/dev/ttyS2` (MAX3232 #2) | `TX=GPIO 15`, `RX=GPIO 16` | Enabled automatically when `uart1_hw_flow=false` |

### 2. MAX3232 RS-232 to DB9 / Cisco RJ45 Rollover Wiring

- Power MAX3232 strictly from **3.3 V** (`3V3` and `GND`) — never 5 V on ESP32 GPIOs.
- Connect ESP32 `TX` (`GPIO 17` S3 / `GPIO 5` C5) -> MAX3232 `T1IN` -> `T1OUT` -> DB9 Pin 3 (DTE TX) or Cisco RJ45 Pin 6 (`RXD` on target).
- Connect ESP32 `RX` (`GPIO 18` S3 / `GPIO 4` C5) <- MAX3232 `R1OUT` <- `R1IN` <- DB9 Pin 2 (DTE RX) or Cisco RJ45 Pin 3 (`TXD` on target).
- Tie `GND` <-> DB9 Pin 5 or Cisco RJ45 Pins 4 & 5.

### 3. ESP32-C5 MAX3232 Console Option

| Function | GPIO / Interface | Notes |
|---|---|---|
| Onboard RGB Locator LED | `GPIO 27` | WS2812 (`neopixelWrite`) |
| Physical `BOOT` Button | `GPIO 28` | Active-low; <2.5s = 60s USB unlock, >=10s = wipe |
| USB-Serial-JTAG (`Serial`) | `D-=GPIO 13`, `D+=GPIO 14` | `WLCINFO?` / `WLC_CTL <json>` |
| `/dev/ttyS1` (MAX3232 UART1) | `TX=GPIO 5`, `RX=GPIO 4` | True hardware BREAK via `uart_write_bytes_with_break` / TX spacing hold |

## USB-OTG Modes (ESP32-S3)

- **`otg_host_vcp` (Zero-Solder Easy Option):** USB-OTG Host with USB Hub support (`CONFIG_USB_HOST_HUBS_SUPPORTED=y`). Supports CDC-ACM, FTDI (`0x0403`), Silicon Labs CP210x (`0x10C4`), WCH CH34x (`0x1A86`), and Prolific PL2303 (`0x067B`) exposed dynamically as `/dev/ttyUSB0`..`/dev/ttyUSB7`. Claims Bulk IN/OUT pipes only (2 host channels per port) so 3+ cables fit comfortably inside ESP32-S3's 8-channel DWC2 controller.
- **`device_composite` (iOS / Android / Laptop Wired USB-C):** TinyUSB `CDC-NCM` Ethernet (`198.18.42.1/24`, DHCP pool `198.18.42.2..10`) + `CDC-ACM` Serial (`5 IN` endpoints total). Delays `tud_network_link_state(0, true)` until `esp_netif` and DHCP server are live to eliminate the iOS DHCP link-state race.
- **`device_hid_kvm`:** `USBHIDKeyboard` + `CDC-ACM` for Crash-Cart BIOS/GRUB keystroke injection (`hid_type`).

## SSHv2 Contracts

- **KEX / Auth / Cipher:** `curve25519-sha256`, `curve25519-sha256@libssh.org`, `ssh-ed25519`, `chacha20-poly1305@openssh.com`, `aes256-ctr`, `aes128-ctr`, `hmac-sha2-256`, `publickey`, `password` (Go-Bag only), RFC 4335 `break` (`~B`), interactive `shell` (`Ctrl-]` local menu).
- **`exec` Contracts:**
  1. `/proc/sys/kernel/hostname` or `wlc-identity-probe` -> `hostname:`, `boot-id:`, `model:`, `serial:`, `firmware:`
  2. `/etc/wlan-commander-release` -> `WC_PRODUCT`, `WC_VERSION`, `WC_COMMIT`
  3. `picocom --baud <baud> -- '<path>'` -> sets baud and bridges SSH channel directly to serial port
  4. `wlc-console-ctl '<json>'` -> dispatches unified JSON-RPC control plane

## BLE Framing (`WLC-BLE-FRAG-v1`)

Messages on the console (`…-0002`) and control (`…-0004`) characteristics may be longer than one ATT PDU (`ATT_MTU - 3` bytes), in both directions. A message that fits and does not start with `0xFE` is sent as it is, so short JSON messages are unchanged. Anything else is split into fragments:

| Bytes | Field |
|---|---|
| 0 | `0xFE` marker |
| 1 | message id (same in every fragment of one message) |
| 2–3 | fragment index, big-endian, from 0 |
| 4–5 | fragment count, big-endian, ≥ 1 |
| 6… | payload, ≥ 1 byte |

Fragments arrive in order; a receiver drops a message on any gap, and index 0 always starts a new one. The board reassembles control messages up to 4096 bytes and console messages up to 2048, keeps a partial message for 10 s, and answers a malformed control fragment with `{"ok":false,"error":"ble_fragment_invalid"}`. The status characteristic (`…-0003`) is not framed. Implementation and tests: `wlc_ble_frag.{h,cpp}`, `test_ble_fragmentation`.

## Status Line

`WLCINFO?` over USB, the BLE status characteristic (`…-0003`) and `info`'s `status_line` all carry one line of space-separated `key=value` tokens:

```
fw=dev0003 product=esp32-s3-console version=2026.12.19+dev0003 serial=7c4fad23367c mode=usb_ble sec=high_permanent prov=1 ports=2 mesh=0 pending_confirm=0 log_bytes=0
```

`prov` is `1` once the board is provisioned and `0` before. A full install erases NVS, which holds the board's authorized keys, SSH host key and settings, so a flasher can read `prov=1` and warn before it does. Readers must ignore keys they do not know; new keys may be added anywhere in the line.

## Building & Testing

```bash
# Build ESP32-S3 (16MB + OPI PSRAM)
arduino-cli compile \
  --fqbn "esp32:esp32:esp32s3:FlashSize=16M,PSRAM=opi,PartitionScheme=custom,USBMode=default,CDCOnBoot=default" \
  --build-property "build.partitions=large_spiffs_16MB" \
  --build-property 'compiler.cpp.extra_flags=-DWLC_FW_GIT="dev0001"' \
  --output-dir /tmp/wlc-s3-console-build \
  firmware/wlc_admin_console

# Build ESP32-C5
arduino-cli compile \
  --fqbn "esp32:esp32:esp32c5:PartitionScheme=min_spiffs,CDCOnBoot=cdc" \
  --build-property 'compiler.cpp.extra_flags=-DWLC_FW_GIT="dev0001"' \
  --output-dir /tmp/wlc-c5-console-build \
  firmware/wlc_admin_console

# Or build both via helper script:
./firmware/wlc_admin_console/build.sh all

# Run host unit + real OpenSSH integration tests on macOS:
./tests/host_console_tests/run_tests.sh
```
