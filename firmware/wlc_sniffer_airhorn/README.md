# C5 all-in-one (`firmware/wlc_sniffer_airhorn`)

Experimental ESP-IDF firmware for screenless 8 MB ESP32-C5 boards combining Bluetooth LE Wi-Fi scanning, USB spectrum sweeps (ESP-SDR), and signed-approval bench RF test modes.

## What it does

- **Wi-Fi scanning over Bluetooth LE:** incorporates the idle-boot BLE sniffer and Passpoint ANQP engine generated from `firmware/wlc_sniffer/wlc_sniffer.ino` (`prepare_sources.py`). Does **not** include the IEEE 802.15.4 Zigbee / Thread listener.
- **USB spectrum snapshots (`MODE SPECTRUM`):** 2.4 and 5 GHz FFT spectrum sweeps over USB using ESPARGOS `esp-sdr` (up to 512 bins at 80 MS/s; levels are relative and uncalibrated; no 6 GHz).
- **Approval-gated bench RF generator (`MODE GENERATOR`):** exclusive raw-PHY mode for 20 MHz 6 Mb/s OFDM packet bursts and narrow CW tones on non-DFS channels (`1–11`, `36–48`, `149–165`), duration `1–30,000` ms, backoff `0–80` quarter-dB steps (default `80` = 20 dB attenuation, uncalibrated). Requires a signed per-device approval and an active 5-second host `PING` / command lease; losing the lease or sending `RELEASE` triggers a full RTC watchdog reset back to idle Wi-Fi / BLE.

### USB control commands

| Command | Behaviour |
|---|---|
| `MODE?`, `WLCINFO?` | Current mode and board/firmware identity |
| `MODE SPECTRUM` | USB spectrum snapshots (refused while in generator mode) |
| `MODE GENERATOR` | Reply `OK REBOOT` and reboot into exclusive raw-PHY RF-test mode (refused if BLE capture or FTM is active) |
| `TXINFO?` | JSON generator state, remaining session budget and limits |
| `TX PACKET channel backoff duration_ms` | Repeated 6 Mb/s OFDM packets (20 MHz) |
| `TX CW channel backoff duration_ms` | Narrow diagnostic CW tone |
| `TXSTOP` | Stop active transmission and stay in generator mode |
| `PING` | Renew the 5-second host generator lease (read-only queries do not renew it) |
| `RELEASE`, `MODE SNIFFER` | Stop RF and reboot via RTC watchdog into idle BLE sniffer mode |

## Boards

- **Screenless ESP32-C5 boards with 8 MB flash** (such as the Seeed Studio XIAO ESP32-C5).
- **4 MB boards are not supported** and are rejected by the browser installer (`required_flash_bytes: 8388608` in [`experimental.json`](../../experimental.json); use **[C5 sniffer](../wlc_sniffer/README.md)** on 4 MB hardware).
- Touchscreen C5 boards need **[C5 touch](../c5_touch/README.md)** instead.

## Install

### Browser USB installer or Unified Linux sensor

- **Desktop Chrome or Edge:** open <https://wlancommander.com/sensors/esp32-c5/flash/>, keep the default **C5 all-in-one** selection, and click **Connect & flash**.
- **Unified Linux sensor (from any phone browser):** plug the 8 MB C5 board into the sensor's USB port, sign in as owner, and open **Device › ESP32 firmware** (backs up the full 8 MiB flash twice before writing and verifies every region).

*Updating from a build older than `2026.12.23`:* older images on chip revision 1.0 could hang when `esptool` requested download mode. If the board hangs one last time while starting this update, hold **BOOT**, tap **RESET**, release **BOOT**, and flash again.

### Manual first install (`esptool`)

Download and verify `c5-all-in-one-image.zip` from the [`c5-all-in-one-2026.12.23` release](https://github.com/WiFivomFranMan/wlan-commander-esp32/releases/tag/c5-all-in-one-2026.12.23), then write all four regions (leave full-flash erase off to retain NVS device approval):

```sh
python3 -m esptool --chip esp32c5 --port /dev/cu.usbmodemXXXX \
  --before no-reset --after watchdog-reset write-flash \
  --flash-mode dio --flash-freq 80m --flash-size 4MB \
  0x2000  bootloader.bin \
  0x8000  partition-table.bin \
  0xe000  ota_data_initial.bin \
  0x10000 wlc_sniffer_sdr.bin
```

## Build

Dependency commits and file digests are pinned in [`dependency-lock.json`](dependency-lock.json) (ESP-IDF 5.5.5, Arduino 3.3.11, NimBLE 2.5.1, ESP-DSP, and ESPARGOS `esp-sdr` `550fadea4d00a9e26ce921c5832167becb3dc20c`), and the complete corresponding source archive `c5-all-in-one-source.tar.xz` is attached to each release.

Use an isolated private SDK copy (`prepare_rf_archive.py` renames seven BSS scratch sections in `librftest.a` so `rf_buffers.ld` places them in the shared reserved SRAM bank at `0x40820000`). From the repository root on an owned Linux or macOS build machine:

```sh
python3 firmware/wlc_sniffer_airhorn/fetch_dependencies.py --output /tmp/wlc-airhorn-deps
export IDF_TOOLS_PATH=/tmp/wlc-airhorn-idf-tools
/tmp/wlc-airhorn-deps/idf/install.sh esp32c5
. /tmp/wlc-airhorn-deps/idf/export.sh
python3 firmware/wlc_sniffer_airhorn/prepare_rf_archive.py \
  --archive "$IDF_PATH/components/esp_phy/lib/esp32c5/librftest.a" \
  --tool-prefix riscv32-esp-elf-
cd firmware/wlc_sniffer_airhorn
idf.py -B /tmp/wlc-airhorn-build -DIDF_TARGET=esp32c5 -DWLC_DEPS_DIR=/tmp/wlc-airhorn-deps build
python3 check_build.py --build /tmp/wlc-airhorn-build --config /tmp/wlc-airhorn-build/sdkconfig
```

`check_build.py` verifies RF scratch placement, 128 KiB heap exclusion, SRAM margins (424 bytes static margin in `2026.12.23`), `adctrig`, SDK settings and binary size (`wlc_sniffer_sdr.bin`). Never use GitHub Actions.

## State and what was tested on real hardware

**State:** Experimental (`2026.12.23`), published in [`experimental.json`](../../experimental.json), on the [GitHub prerelease `c5-all-in-one-2026.12.23`](https://github.com/WiFivomFranMan/wlan-commander-esp32/releases/tag/c5-all-in-one-2026.12.23), and on `wlancommander.com` (default option in the C5 browser installer).

- **Tested on December 23, 2026 (`2026.12.23`):** one 8 MB screenless ESP32-C5 board (chip revision 1.0) driven by USB and BLE scripts on a Mac (no phone):
  - All four published flash regions written with post-write digest verification.
  - USB download-mode entry succeeded 10 of 10 times without BOOT or RESET.
  - Complete USB spectrum sweeps at 80 MS/s on 2.4 and 5 GHz (~313 spectra/s on 2.4 GHz and ~318/s on 5 GHz at 256 bins; ~166/s and ~176/s at 512 bins).
  - Four rounds of USB spectrum followed by BLE Wi-Fi capture (4/4 passed).
  - 5 minutes of continuous 2.4 / 5 GHz Wi-Fi capture over BLE (~28,300 frames, no gap over 1 s, 183 frames / 0.6% dropped by a full queue).
- **Tested on earlier builds:** November 27 BLE AP/client scan and Stop on channels 6 and 36 with Pixel 6 Pro / Android 16 / app build 170 on the `2026.11.26` build; October 16-board flash check; earlier Mac bench observation of 2.4 GHz and nine non-DFS 5 GHz packet/CW outputs plus explicit stop and 5 s lease-loss cessation on channels 1 and 36.
- **Not tested with `2026.12.23`:** a phone or the WLAN Commander app, any RF transmission (`MODE GENERATOR`), 802.11mc FTM ranging, BLE reconnect loops, runs longer than 5 minutes, or a second board. Across all builds, calibrated transmit power (dBm), AirHORN duty-cycle equivalence, and the 50 ms `esp_timer` fallback under an injected PHY hang have never been verified.

See [`docs/experimental-c5.md`](../../docs/experimental-c5.md) and [`docs/hardware-measurements.md`](../../docs/hardware-measurements.md) for full details.

## Licence

**GPL-3.0-or-later** — see [`LICENSE`](LICENSE) and [`NOTICE`](NOTICE).

This combined binary (`wlc_sniffer_sdr.bin`) integrates ESPARGOS [`esp-sdr`](https://github.com/ESPARGOS/esp-sdr) (GPL-3.0) with generated code from the MIT `wlc_sniffer` sketch and pinned Apache-2.0 / LGPL-2.1 SDK libraries (`esp-dsp`, `NimBLE-Arduino`, `arduino-esp32`, `esp-idf`). Complete corresponding source (`c5-all-in-one-source.tar.xz`) is published alongside every binary release.
