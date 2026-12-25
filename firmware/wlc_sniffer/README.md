# C5 sniffer (`firmware/wlc_sniffer`)

Stable Bluetooth LE Wi-Fi management-frame and Passpoint ANQP sensor firmware for screenless ESP32-C5 boards, with receive-only IEEE 802.15.4 listening for Zigbee and Thread networks.

## What it does

- **2.4 and 5 GHz Wi-Fi promiscuous capture** at 20 or 40 MHz (`MGMT|CTRL` frames by default), wrapped in a synthesized radiotap header (channel and RSSI, without fabricated PHY rate flags or FCS tail bytes) and streamed to the WLAN Commander app as BLE GATT notifications.
- **Passpoint GAS / ANQP querying** (`0x03 SET_POKE_ENABLE`), off by default and transmitted through `esp_wifi_action_tx_req` only while `run=1`, so one board sends queries and captures the addressed replies.
- **Receive-only Zigbee and Thread listening** (IEEE 802.15.4, channels 11–26, `wlc_ieee802154.h`), added in `2026.12.23+ba478e1` for WLAN Commander build 186 and later. The C5 has one 2.4 GHz front end, so Wi-Fi scanning pauses while 802.15.4 listening runs; hardware automatic acknowledgement is explicitly disabled and checked on every status cycle.
- **802.11mc FTM initiator** (`0x07` / `0x08`) while capture is stopped.
- **Idle boot:** the board advertises over BLE as `WLC C5 SNIFFER` with `run=0` and neither hops nor transmits until the app sends `0x04 SET_RUN 1`. If the Bluetooth link drops for 15 seconds, the board stops itself.

Full GATT service UUIDs, opcodes, fragmentation tags, status keys and LED colours are documented in [`docs/c5-ble-protocol.md`](../../docs/c5-ble-protocol.md).

## Boards

Any screenless ESP32-C5 board with a USB data connection and **4 MB or 8 MB** of flash:

| Board | Flash | Notes |
|---|---|---|
| [Seeed Studio XIAO ESP32-C5](https://www.seeedstudio.com/Seeed-Studio-XIAO-ESP32C5-p-6609.html) | 8 MB flash + 8 MB PSRAM | Primary board used for development and December 23 testing |
| [M5Stack Stamp-C5](https://docs.m5stack.com/en/core/Stamp-C5) | 4 MB flash | Fits the `min_spiffs` dual-OTA layout (~1.41 MB app in a 1.92 MB slot) |

**C5 sniffer** is the only current C5 image that fits 4 MB boards and the only one with Zigbee / Thread listening. It has no USB spectrum or LCD driver.

## Install

### Browser USB installer (recommended)

Open <https://wlancommander.com/sensors/esp32-c5/flash/> in desktop Chrome or Edge, connect the board with a USB data cable, select **C5 sniffer**, and click **Connect & flash**.

### Command line (`esptool`)

From the repository root, write all four first-install regions:

```sh
esptool --port /dev/cu.usbmodemXXXX --no-stub write-flash \
  --flash-mode dio --flash-freq 80m --flash-size 4MB \
  0x2000  firmware/2026.12.23+ba478e1/wlc_sniffer.ino.bootloader.bin \
  0x8000  firmware/2026.12.23+ba478e1/wlc_sniffer.ino.partitions.bin \
  0xe000  firmware/2026.12.23+ba478e1/boot_app0.bin \
  0x10000 firmware/2026.12.23+ba478e1/wlc_sniffer.ino.bin
```

`--no-stub` avoids stub-loader startup failures observed on some C5 boards. If a board does not enter download mode automatically, hold **BOOT**, press and release **RESET**, release **BOOT**, and retry. A freshly flashed idle board prints `fw=ba478e1` and `run=0 ... cap=0` on USB serial at 115200 baud every two seconds.

Boards still running the September release (`2026.09.07+1876915`) should be updated: without the rx5 backpressure fix, BLE forwarding can stall after a few minutes of capture.

## Build

Requires [Arduino CLI](https://arduino.github.io/arduino-cli/), `esp32:esp32@3.3.11` (ESP-IDF 5.5.5) and `NimBLE-Arduino@2.5.1`. The default partition scheme is too small; `PartitionScheme=min_spiffs` is required.

```sh
export ARDUINO_BOARD_MANAGER_ADDITIONAL_URLS=https://raw.githubusercontent.com/espressif/arduino-esp32/gh-pages/package_esp32_index.json
arduino-cli core install esp32:esp32@3.3.11
arduino-cli lib install "NimBLE-Arduino@2.5.1"

SHA="$(git rev-parse --short=7 HEAD)"
FQBN="esp32:esp32:esp32c5:PartitionScheme=min_spiffs,CDCOnBoot=cdc,DebugLevel=none"
arduino-cli compile \
  --fqbn "$FQBN" \
  --build-property "compiler.cpp.extra_flags=-DWLC_FW_GIT=\"$SHA\"" \
  --output-dir /tmp/wlc-sniffer-build \
  firmware/wlc_sniffer
```

To omit local home-directory paths from library `assert` strings in distributable binaries, pass `-fmacro-prefix-map=$HOME=/src...` with an isolated `ARDUINO_BUILD_CACHE_PATH`.

## State and what was tested on real hardware

**State:** Stable (`2026.12.23+ba478e1`), published in [`firmware/2026.12.23+ba478e1/`](../2026.12.23+ba478e1/), [`manifest.json`](../../manifest.json), [`ota.json`](../../ota.json), on the [GitHub release `c5-sniffer-2026.12.23-ba478e1`](https://github.com/WiFivomFranMan/wlan-commander-esp32/releases/tag/c5-sniffer-2026.12.23-ba478e1), and on `wlancommander.com`.

- **Tested on December 23, 2026 (`2026.12.23+ba478e1`):** one 8 MB ESP32-C5 board (chip revision 1.0) driven over USB and Bluetooth LE from a Mac test host (no phone):
  - All four published flash regions written and read back byte-identical.
  - 12 minutes of continuous 2.4 and 5 GHz Wi-Fi capture over BLE (~51,700 frames, 0 ring drops, no gap over 1 s).
  - 10 minutes of IEEE 802.15.4 listening on channel 25 (914 frames across 8 nearby networks, 0 queue drops, 0 radio errors, `zack=0` throughout).
  - Automatic stop after BLE disconnect, then clean return to dual-band Wi-Fi capture without replugging USB.
- **Tested on earlier builds:** rx5 sustained BLE backpressure runs against Android phones (12 min 26 s at MTU 517 and 10 min 14 s at MTU 513 with zero ring/batch drops and exact record counts) and single-board Passpoint ANQP TX/RX capture across five physical C5 boards.
- **Not tested with `2026.12.23+ba478e1`:** a phone or the WLAN Commander mobile app against this exact binary, a known Thread network, a physical 4 MB board, a second board, an independent second 802.15.4 receiver confirming zero RF transmission while listening, or the exact 802.15.4 frame miss rate while BLE shares the 2.4 GHz radio.

See [`docs/hardware-measurements.md`](../../docs/hardware-measurements.md) for the full measurement record.

## Licence

**MIT** — see [`LICENSE`](../../LICENSE).

Dual-band C5 promiscuous capture setup derives in part from CodeHedge's [`ESP32DualBandWardriver`](https://github.com/CodeHedge/ESP32DualBandWardriver) (MIT). The BLE protocol, fragmentation, backpressure guard, Passpoint ANQP requester and IEEE 802.15.4 listener are original to this project.
