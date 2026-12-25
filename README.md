# WLAN Commander — ESP32 firmware

Firmware for the ESP32 boards used with [WLAN Commander](https://wlancommander.com/): three Wi-Fi and spectrum firmwares for **ESP32-C5**, and one serial console firmware for **ESP32-S3**.

## Which firmware do I need?

| Firmware | Board and flash | What it does | How to install | State and what was tried | Licence |
|---|---|---|---|---|---|
| **[C5 sniffer](#c5-sniffer)**<br>[`firmware/wlc_sniffer/`](firmware/wlc_sniffer/) | Screenless ESP32-C5, 4 or 8 MB (Seeed XIAO ESP32-C5, M5Stack Stamp-C5) | 2.4 / 5 GHz Wi-Fi management and control capture plus Passpoint ANQP over Bluetooth LE, and receive-only Zigbee / Thread listening (802.15.4 ch 11–26) | [C5 USB installer](https://wlancommander.com/sensors/esp32-c5/flash/) (pick **C5 sniffer**) or `esptool` | **Stable** (`2026.12.23+ba478e1`). Dec 23 build checked on one 8 MB C5 from a Mac (12 min Wi-Fi BLE + 10 min ch 25 listen); earlier rx5 BLE tested with Android phones; Dec 23 build not yet checked on a phone or 4 MB board | MIT ([`LICENSE`](LICENSE)) |
| **[C5 all-in-one](#c5-all-in-one)**<br>[`firmware/wlc_sniffer_airhorn/`](firmware/wlc_sniffer_airhorn/) | Screenless ESP32-C5, 8 MB only | Wi-Fi scanning over Bluetooth LE, USB spectrum sweeps (ESP-SDR), and signed-approval RF test tools. No Zigbee or Thread | [C5 USB installer](https://wlancommander.com/sensors/esp32-c5/flash/) (default) or Unified sensor **Device › ESP32 firmware** | **Experimental** (`2026.12.23`). Dec 23 build checked on one 8 MB C5 from a Mac (10/10 download mode, 2.4 / 5 GHz spectrum, 5 min Wi-Fi BLE); not checked with a phone, RF transmit, or FTM ranging | GPL-3.0-or-later ([`LICENSE`](firmware/wlc_sniffer_airhorn/LICENSE)) |
| **[C5 touch](#c5-touch)**<br>[`firmware/c5_touch/`](firmware/c5_touch/) | Waveshare ESP32-C5-Touch-LCD-2.8 (32 MB) or 1.69 (16 MB) | On-screen Wi-Fi scan, clients, Passpoint, spectrum and approval-gated RF tools, plus Bluetooth LE capture (`wlc_touch` launcher + `wlc_sensor` engine) | [C5 USB installer](https://wlancommander.com/sensors/esp32-c5/flash/) (pick 2.8" or 1.69") | **Experimental** (`2026.11.26` sensor + Oct 28 launcher). 1.69" flashed and checked with Pixel 6 Pro BLE scan/Stop and framebuffer; 2.8" Nov 26 sensor slot has build checks only | `wlc_sensor`: GPL-3.0-or-later; `wlc_touch`: MIT + Apache-2.0 / BSD |
| **[S3 console](#s3-console)**<br>[`firmware/wlc_admin_console/`](firmware/wlc_admin_console/) | Hosyond / DevKitC-1 ESP32-S3 N16R8 (16 MB flash, 8 MB OPI PSRAM) + MAX3232 or USB serial cable | Out-of-band RS-232 and USB serial console over Bluetooth LE, USB-C Ethernet (`198.18.42.1`), SoftAP hotspot, Wi-Fi, or linked boards. Not a Wi-Fi sniffer | [S3 USB installer & provisioner](https://wlancommander.com/sensors/esp32-s3/flash/) | **Beta** (`2026.12.19+dev0004`, live on website; no GitHub release yet). Tried on one S3 board via Android BLE, USB-C SSH, and hotspot SSH; iPhone app, LAN Wi-Fi / 802.1X, mesh, USB serial cables and HID mode untested on hardware | MIT ([`LICENSE`](LICENSE)) |

Browser installers need desktop Chrome or Edge (Web Serial) and a USB data cable. Photos, printable cases and wiring diagrams are on the [ESP32-C5 guide](https://wlancommander.com/sensors/esp32-c5/) and the [ESP32-S3 serial console guide](https://wlancommander.com/sensors/esp32-s3/).

---

## C5 sniffer

Small Arduino / NimBLE firmware for screenless 4 MB and 8 MB ESP32-C5 boards. It boots idle (`run=0`), streams 2.4 / 5 GHz management and control frames in radiotap format over Bluetooth LE when started by the app, queries Passpoint ANQP when enabled, and is the only C5 image that listens for Zigbee and Thread (IEEE 802.15.4, channels 11–26, receive-only). Boards still on September firmware (`2026.09.07+1876915`) should update so capture does not stall after a few minutes.

- Firmware guide, install and build: [`firmware/wlc_sniffer/README.md`](firmware/wlc_sniffer/README.md)
- Wire protocol and status fields: [`docs/c5-ble-protocol.md`](docs/c5-ble-protocol.md)

## C5 all-in-one

Experimental ESP-IDF image for screenless 8 MB ESP32-C5 boards combining the BLE Wi-Fi sniffer, USB spectrum snapshots (ESP-SDR, 2.4 and 5 GHz, relative uncalibrated levels), and signed-approval bench RF test modes. It does not fit 4 MB boards and does not include the Zigbee / Thread listener.

- Firmware guide, USB commands and reproducible build: [`firmware/wlc_sniffer_airhorn/README.md`](firmware/wlc_sniffer_airhorn/README.md)
- Release history and hardware checks: [`docs/experimental-c5.md`](docs/experimental-c5.md)

## C5 touch

Experimental dual-partition ESP-IDF firmware for the Waveshare ESP32-C5-Touch-LCD-2.8 (32 MB, 240×320) and Touch-LCD-1.69 (16 MB, 240×280): a touchscreen launcher in `ota_0` (`wlc_touch.bin`) paired with a combined BLE sniffer, local spectrum and approval-gated RF engine in `ota_1` (`wlc_sensor.bin`). Do not flash a screenless image onto a display board or mix the 2.8-inch and 1.69-inch layouts.

- Firmware guide, partition offsets and build: [`firmware/c5_touch/README.md`](firmware/c5_touch/README.md)
- Sensor partition commands and checks: [`firmware/c5_touch/firmware/wlc_sensor/README.md`](firmware/c5_touch/firmware/wlc_sensor/README.md)

## S3 console

Out-of-band serial console server (`wlc_admin_console`) for 16 MB ESP32-S3 N16R8 boards (with an unshipped ESP32-C5 UART build target). Unprovisioned boards boot with Wi-Fi completely off; once set up over USB, they bridge RS-232 (MAX3232) or USB serial ports to the WLAN Commander app over Bluetooth LE and to SSHv2 (`ssh-ed25519`) over wired USB-C CDC-NCM, a rescue SoftAP, or Wi-Fi.

- Firmware guide, pinouts, SSH/BLE contracts and host tests: [`firmware/wlc_admin_console/README.md`](firmware/wlc_admin_console/README.md)
- Setup and connection walkthrough: <https://wlancommander.com/guides/serial-console/>

---

## Licences and complete corresponding source

MIT and GPL-3.0-or-later code live side by side in this repository in separate directories and separate compiled binaries. The WLAN Commander mobile apps and shared Rust core are not open source and do not link `esp-sdr` or any GPL firmware code.

| Binary or bundle | Source folder | Licence | Corresponding source |
|---|---|---|---|
| `wlc_sniffer.ino.bin` (**C5 sniffer**) | [`firmware/wlc_sniffer/`](firmware/wlc_sniffer/) | **MIT** — [`LICENSE`](LICENSE) (includes MIT lineage credit to CodeHedge's `ESP32DualBandWardriver`) | This folder plus `wlc-sniffer-<version>-source.tar.xz` on each [`c5-sniffer-*` release](https://github.com/WiFivomFranMan/wlan-commander-esp32/releases) |
| `wlc_admin_console.bin` (**S3 console**) | [`firmware/wlc_admin_console/`](firmware/wlc_admin_console/) | **MIT** — [`LICENSE`](LICENSE) | This folder (`firmware/wlc_admin_console/` and `tests/host_console_tests/`) |
| `wlc_sniffer_sdr.bin` (**C5 all-in-one**) | [`firmware/wlc_sniffer_airhorn/`](firmware/wlc_sniffer_airhorn/) | **GPL-3.0-or-later** — [`LICENSE`](firmware/wlc_sniffer_airhorn/LICENSE), [`NOTICE`](firmware/wlc_sniffer_airhorn/NOTICE) | Complete corresponding source (this folder, generated inclusion of `wlc_sniffer.ino`, `sdkconfig`, build scripts, and pinned ESP-IDF, Arduino-ESP32, NimBLE-Arduino, ESPARGOS `esp-sdr` and `esp-dsp` trees) is published as `c5-all-in-one-source.tar.xz` in [`experimental.json`](experimental.json) and on each `c5-all-in-one-*` GitHub release |
| `wlc_sensor.bin` (**C5 touch**, `ota_1` slot) | [`firmware/c5_touch/firmware/wlc_sensor/`](firmware/c5_touch/firmware/wlc_sensor/) | **GPL-3.0-or-later** — [`LICENSE`](firmware/c5_touch/firmware/wlc_sensor/LICENSE), [`NOTICE`](firmware/c5_touch/firmware/wlc_sensor/NOTICE) | Complete corresponding source is published across `c5-touch-source.tar.xz` plus the shared pinned SDK archive `c5-all-in-one-source.tar.xz` named in [`touchscreen.json`](touchscreen.json) and on each `c5-touch-*` GitHub release |
| `wlc_touch.bin` (**C5 touch**, `ota_0` launcher) | [`firmware/c5_touch/firmware/wlc_touch/`](firmware/c5_touch/firmware/wlc_touch/), [`components/`](firmware/c5_touch/components/), [`third_party/`](firmware/c5_touch/third_party/) | **MIT** project code + **Apache-2.0 / MIT / BSD** third-party display and UI libraries (Waveshare BSP, `esp-brookesia`, LVGL, `shtc3`; see `third_party/*/LICENSE`) | Separate flash partition (`ota_0`); does not link `esp-sdr`. Full managed-component source is included in `c5-touch-source.tar.xz` |
| Browser USB installer & provisioner | [`web-installer/`](web-installer/) | **MIT** project code; bundled ESP Web Tools and `esptool-js` **Apache-2.0**, Lit **BSD-3-Clause** ([`THIRD-PARTY-NOTICES.txt`](web-installer/THIRD-PARTY-NOTICES.txt)) | [`web-installer/`](web-installer/) |
| `bootloader.bin`, `partitions.bin`, `boot_app0.bin`, `ota_data_initial.bin` | Espressif ESP-IDF / Arduino-ESP32 build outputs | **Apache-2.0 / LGPL-2.1** (Espressif SDK components) | Pinned in `dependency-lock.json` and included in the release source archives |

---

## Status, measurements and fixed addresses

- Project status table (versions, where published, what works, what was never tried): [`docs/STATUS.md`](docs/STATUS.md)
- Detailed C5 hardware measurements and release checks: [`docs/hardware-measurements.md`](docs/hardware-measurements.md) and [`docs/experimental-c5.md`](docs/experimental-c5.md)
- Owned-machine publication runbook (no GitHub Actions): [`docs/publishing.md`](docs/publishing.md)

Root files (`manifest.json`, `ota.json`, `experimental.json`, `touchscreen.json`, `index.html`, `.nojekyll`, `keys/01-release-2026.pub`, `firmware/*.bin` and `firmware/<version>/`) stay at fixed paths for deployed boards, the mobile app, the website and release verifiers.
