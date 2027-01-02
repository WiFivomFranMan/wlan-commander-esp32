# WLAN Commander — ESP32 firmware

Firmware for the ESP32 boards used with [WLAN Commander](https://wlancommander.com/): three Wi-Fi and spectrum firmwares for **ESP32-C5**, and one serial console firmware for **ESP32-S3**.

## Which firmware do I need?

| Firmware | Board | What it does | Install | State |
|---|---|---|---|---|
| **[C5 sniffer](#c5-sniffer)** | ESP32-C5 without a screen, 4 or 8 MB | Wi-Fi capture (2.4 / 5 GHz) over Bluetooth LE; listens to Zigbee and Thread | [In the browser](https://wlancommander.com/sensors/esp32-c5/flash/), pick **C5 sniffer** | **Stable** |
| **[C5 all-in-one](#c5-all-in-one)** | ESP32-C5 without a screen, 8 MB only | Wi-Fi capture, USB spectrum, approved RF tests; no Zigbee or Thread | [In the browser](https://wlancommander.com/sensors/esp32-c5/flash/), default choice | **Experimental** |
| **[C5 touch](#c5-touch)** | Waveshare ESP32-C5-Touch-LCD, 2.8" or 1.69" | Wi-Fi scan, clients and spectrum on its own screen, plus capture over Bluetooth LE | [In the browser](https://wlancommander.com/sensors/esp32-c5/flash/), pick your screen size | **Experimental** |
| **[S3 console](#s3-console)** | ESP32-S3 N16R8 (16 MB) with a MAX3232 or USB serial cable | Serial console for switches and routers over Bluetooth LE, USB-C or Wi-Fi; not a Wi-Fi sniffer | [In the browser](https://wlancommander.com/sensors/esp32-s3/flash/) | **Beta** |

Versions, and what was and was not tried on real boards: [`docs/STATUS.md`](docs/STATUS.md). Licences: [below](#licences-and-complete-corresponding-source).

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
- Also for boards with a touch screen, which you build yourself: [`boards/`](boards/README.md)
- Setup and connection walkthrough: <https://wlancommander.com/guides/serial-console/>
- Printed case, with its source: [`hardware/s3-console-case/`](hardware/s3-console-case/README.md)
- Handheld case for the Waveshare 3.5 inch S3 board with two serial ports, R2.4, printed and fitted: [`hardware/waveshare-s3-touch-lcd-3.5-case/`](hardware/waveshare-s3-touch-lcd-3.5-case/README.md)
- Eight-port console HAT for the same board, four RJ45 and four USB-A consoles. Design in progress, not built or tested, help welcome: [`hardware/waveshare-s3-touch-lcd-3.5-console-hat/`](hardware/waveshare-s3-touch-lcd-3.5-console-hat/README.md)

---

## Licences and complete corresponding source

MIT and GPL-3.0-or-later code live side by side in this repository in separate directories and separate compiled binaries. The WLAN Commander mobile apps and shared Rust core are not open source and do not link `esp-sdr` or any GPL firmware code.

| Binary or bundle | Source folder | Licence | Corresponding source |
|---|---|---|---|
| `wlc_sniffer.ino.bin` (**C5 sniffer**) | [`firmware/wlc_sniffer/`](firmware/wlc_sniffer/) | **MIT** — [`LICENSE`](LICENSE) (includes MIT lineage credit to CodeHedge's `ESP32DualBandWardriver`) | This folder plus `wlc-sniffer-<version>-source.tar.xz` on each [`c5-sniffer-*` release](https://github.com/WiFivomFranMan/wlan-commander-esp32/releases) |
| `wlc_admin_console.bin` (**S3 console**) | [`firmware/wlc_admin_console/`](firmware/wlc_admin_console/) | Our code **MIT** — [`LICENSE`](LICENSE). The image also contains code under other licences, among them **LGPL-2.1-or-later** (Arduino core): [`THIRD-PARTY-NOTICES.txt`](firmware/wlc_admin_console/THIRD-PARTY-NOTICES.txt) | This folder (`firmware/wlc_admin_console/` and `tests/host_console_tests/`); it is ahead of the released firmware. The [release](https://github.com/WiFivomFranMan/wlan-commander-esp32/releases/tag/s3-console-2026.12.19-dev0006) has the matching source archive, which also holds the Arduino core and NimBLE-Arduino sources |
| `wlc_sniffer_sdr.bin` (**C5 all-in-one**) | [`firmware/wlc_sniffer_airhorn/`](firmware/wlc_sniffer_airhorn/) | **GPL-3.0-or-later** — [`LICENSE`](firmware/wlc_sniffer_airhorn/LICENSE), [`NOTICE`](firmware/wlc_sniffer_airhorn/NOTICE) | Complete corresponding source (this folder, generated inclusion of `wlc_sniffer.ino`, `sdkconfig`, build scripts, and pinned ESP-IDF, Arduino-ESP32, NimBLE-Arduino, ESPARGOS `esp-sdr` and `esp-dsp` trees) is published as `c5-all-in-one-source.tar.xz` in [`experimental.json`](experimental.json) and on each `c5-all-in-one-*` GitHub release |
| `wlc_sensor.bin` (**C5 touch**, `ota_1` slot) | [`firmware/c5_touch/firmware/wlc_sensor/`](firmware/c5_touch/firmware/wlc_sensor/) | **GPL-3.0-or-later** — [`LICENSE`](firmware/c5_touch/firmware/wlc_sensor/LICENSE), [`NOTICE`](firmware/c5_touch/firmware/wlc_sensor/NOTICE) | Complete corresponding source is published across `c5-touch-source.tar.xz` plus the shared pinned SDK archive `c5-all-in-one-source.tar.xz` named in [`touchscreen.json`](touchscreen.json) and on each `c5-touch-*` GitHub release |
| `wlc_touch.bin` (**C5 touch**, `ota_0` launcher) | [`firmware/c5_touch/firmware/wlc_touch/`](firmware/c5_touch/firmware/wlc_touch/), [`components/`](firmware/c5_touch/components/), [`third_party/`](firmware/c5_touch/third_party/) | **MIT** project code + **Apache-2.0 / MIT / BSD** third-party display and UI libraries (Waveshare BSP, `esp-brookesia`, LVGL, `shtc3`; see `third_party/*/LICENSE`) | Separate flash partition (`ota_0`); does not link `esp-sdr`. Full managed-component source is included in `c5-touch-source.tar.xz` |
| Browser USB installer & provisioner | [`web-installer/`](web-installer/) | **MIT** project code; bundled ESP Web Tools and `esptool-js` **Apache-2.0**, Lit **BSD-3-Clause** ([`THIRD-PARTY-NOTICES.txt`](web-installer/THIRD-PARTY-NOTICES.txt)) | [`web-installer/`](web-installer/) |
| Printed case for the **S3 console** | [`hardware/s3-console-case/`](hardware/s3-console-case/) | **CC BY 4.0** — [`LICENSE`](hardware/s3-console-case/LICENSE) | OpenSCAD source and STL files in this folder |
| Handheld case for the **Waveshare 3.5 inch S3 board** | [`hardware/waveshare-s3-touch-lcd-3.5-case/`](hardware/waveshare-s3-touch-lcd-3.5-case/) | **CC BY 4.0** — [`LICENSE`](hardware/waveshare-s3-touch-lcd-3.5-case/LICENSE) | STEP, STL and source text in this folder |
| Eight-port console HAT for the **Waveshare 3.5 inch S3 board** (design in progress) | [`hardware/waveshare-s3-touch-lcd-3.5-console-hat/`](hardware/waveshare-s3-touch-lcd-3.5-console-hat/) | **CC BY 4.0** — [`LICENSE`](hardware/waveshare-s3-touch-lcd-3.5-console-hat/LICENSE) | Circuit data, drawing, STEP and source text in this folder |
| `bootloader.bin`, `partitions.bin`, `boot_app0.bin`, `ota_data_initial.bin` | Espressif ESP-IDF / Arduino-ESP32 build outputs | **Apache-2.0 / LGPL-2.1** (Espressif SDK components) | Pinned in `dependency-lock.json` and included in the release source archives |

---

## Helping, and adding a board

Repairs, new boards and printable cases are welcome: [`CONTRIBUTING.md`](CONTRIBUTING.md). If you work with a coding agent, it should read [`AGENTS.md`](AGENTS.md). Boards with their own wiring are listed in [`boards/`](boards/README.md).

---

## Status, measurements and fixed addresses

- Project status table (versions, where published, what works, what was never tried): [`docs/STATUS.md`](docs/STATUS.md)
- Detailed C5 hardware measurements and release checks: [`docs/hardware-measurements.md`](docs/hardware-measurements.md) and [`docs/experimental-c5.md`](docs/experimental-c5.md)
- Owned-machine publication runbook (no GitHub Actions): [`docs/publishing.md`](docs/publishing.md)

Root files (`manifest.json`, `ota.json`, `experimental.json`, `touchscreen.json`, `index.html`, `.nojekyll`, `keys/01-release-2026.pub`, `firmware/*.bin` and `firmware/<version>/`) stay at fixed paths for deployed boards, the mobile app, the website and release verifiers.
