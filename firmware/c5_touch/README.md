# C5 touch (`firmware/c5_touch`)

Experimental dual-partition ESP-IDF touchscreen launcher and combined Wi-Fi / spectrum / RF-tool firmware for Waveshare ESP32-C5 Touch-LCD boards.

## What it does

**C5 touch** installs two cooperating applications into separate flash partitions:

- **`wlc_touch.bin` (`ota_0` at `0x20000`, `firmware/wlc_touch/`):** LVGL / `esp-brookesia` touchscreen launcher with standalone on-screen **Scan**, **Clients**, **Passpoint** (defaults to WFA HS2.0 vendor IE; optional **Include Interworking-only** toggle for 802.11u advertisements), **Spectrum**, and approval-gated **AirHORN** controls.
- **`wlc_sensor.bin` (`ota_1` at `0x720000`, `firmware/wlc_sensor/`):** headless radio engine retaining the Bluetooth LE Wi-Fi sniffer (`rx5` forwarding fix), USB and on-screen 2.4 / 5 GHz spectrum sweeps, and signed-approval RF generator modes. Does **not** include the IEEE 802.15.4 Zigbee / Thread listener.

<a id="touchscreen-airhorn-and-dfs-events"></a>
### AirHORN and DFS radar repeat controls

- Requires a cryptographic per-device approval stored in NVS (`0x9000`) plus a fresh per-session shielding acknowledgement (15-minute session cap).
- Attenuation offers one-tap **0 dB**, **10 dB** and **20 dB** presets (`0`, `40`, `80` quarter-dB backoff steps) alongside 0.25 dB fine steps; levels are uncalibrated.
- **DFS radar repeat** (workflow 4, alongside one-shot workflow 3) runs `1–100` finite CW-gated preset events separated by a `1–30,000` ms gap (reserving 1 s of setup budget per event), with Stop serviced during gaps. Each event carries a brief CW tuning transient; radiated pulse timing and access-point DFS detection are unverified.

USB commands and radio-ownership rules for the `ota_1` sensor engine are documented in [`firmware/wlc_sensor/README.md`](firmware/wlc_sensor/README.md).

## Boards

Supported only on these two exact Waveshare ESP32-C5 models (never swap images between them or flash a screenless image onto a display board):

| Model | Display | Required flash | Current version (`touchscreen.json`) |
|---|---|---|---|
| **Waveshare ESP32-C5-Touch-LCD-2.8** | 2.8-inch, 240×320 (`cst3530` touch) | **32 MB** (`33,554,432` bytes) | `2026.11.26+sensor6f277e01` (Oct 28 launcher + Nov 26 sensor) |
| **Waveshare ESP32-C5-Touch-LCD-1.69** | 1.69-inch, 240×280 | **16 MB** (`16,777,216` bytes) | `2026.11.26+sensor93c5f2f5` (Oct 28 launcher + Nov 26 sensor) |

## Install

### Browser USB installer (recommended)

Open <https://wlancommander.com/sensors/esp32-c5/flash/> in desktop Chrome or Edge, select your exact **2.8-inch (32 MB)** or **1.69-inch (16 MB)** Waveshare board, leave **Erase device** unchecked if preserving an existing NVS device approval, and click **Connect & flash**. The installer verifies chip family, JEDEC flash size, SHA-256 before writing and device MD5 after writing.

### Manual first install (`esptool`)

Download and verify `c5-touch-2_8-image.zip` or `c5-touch-1_69-image.zip` from [`c5-touch-2026.11.26-9b539ed`](https://github.com/WiFivomFranMan/wlan-commander-esp32/releases/tag/c5-touch-2026.11.26-9b539ed) (exact sizes and digests in [`touchscreen.json`](../../touchscreen.json)), then write all five regions without erasing NVS at `0x9000`:

| Region | Offset | File |
|---|---|---|
| Bootloader | `0x2000` | `bootloader.bin` |
| Partition table | `0x8000` | `partition-table.bin` |
| OTA data | `0xd000` | `ota_data_initial.bin` |
| Touchscreen launcher (`ota_0`) | `0x20000` | `wlc_touch.bin` |
| Sensor / spectrum / RF engine (`ota_1`) | `0x720000` | `wlc_sensor.bin` |

For `ota_1`-only developer updates after a complete five-region install, `tools/device_tool.py flash --slot ota_1` updates `wlc_sensor.bin` while preserving `ota_0` and NVS.

## Build

Rebuilding from a release requires **both** corresponding-source archives listed in [`touchscreen.json`](../../touchscreen.json):

1. `c5-touch-source.tar.xz` (touchscreen sources, managed components, board `sdkconfig` and `sensor-sdkconfig` files for `2_8` and `1_69`).
2. `c5-all-in-one-source.tar.xz` (shared pinned ESP-IDF 5.5.5, Arduino 3.3.11, NimBLE 2.5.1, ESP-DSP, and ESPARGOS `esp-sdr` `550fadea4d00a9e26ce921c5832167becb3dc20c`).

Relocate the frozen `dependencies.lock.2_8` / `dependencies.lock.1_69` local component path to your extracted `third_party/` directory, or build on an owned Linux build host via `scripts/remote-build.sh`:

```sh
cd firmware/c5_touch
WLC_BUILD_HOST=your-build-host scripts/remote-build.sh wlc_touch 2_8
WLC_BUILD_HOST=your-build-host scripts/remote-build.sh wlc_sensor 2_8
WLC_BUILD_HOST=your-build-host scripts/remote-build.sh wlc_touch 1_69
WLC_BUILD_HOST=your-build-host scripts/remote-build.sh wlc_sensor 1_69
python3 firmware/wlc_sensor/check_build.py \
  --build artifacts/wlc_sensor-2_8 \
  --config artifacts/wlc_sensor-2_8/sdkconfig
```

Host unit tests for survey parsing and generator session rules live in `tests/survey/` and `tests/generator/` (`make -C tests/generator check`, `make -C tests/survey test` on a build machine). Never use GitHub Actions.

## State and what was tested on real hardware

**State:** Experimental (`2026.11.26+sensor6f277e01` for 2.8" and `2026.11.26+sensor93c5f2f5` for 1.69"; October 28 launcher bytes + November 26 `rx5` sensor slot), published in [`touchscreen.json`](../../touchscreen.json), on the [GitHub prerelease `c5-touch-2026.11.26-9b539ed`](https://github.com/WiFivomFranMan/wlan-commander-esp32/releases/tag/c5-touch-2026.11.26-9b539ed), and on `wlancommander.com`.

- **1.69-inch (16 MB) — tested on real hardware (November 27, 2026):** one physical Waveshare Touch-LCD-1.69 board flashed all five published regions with independent readback verification, rendered the launcher framebuffer and software Sensor navigation, and completed BLE AP/client scanning on channels 6 and 36 plus BLE Stop (independently confirmed over USB) with a Pixel 6 Pro / Android 16 / app build 170.
- **2.8-inch (32 MB) — tested on earlier October builds only:** one physical Touch-LCD-2.8 passed October 12 live Scan, Clients, Passpoint toggle, local spectrum (8,233 frames, 549 sweeps) and signed NVS approval checks, plus October 28 `ota_1` 20-event DFS radar-repeat and mid-gap Stop checks (all driven via USB console UI hooks, with uncalibrated analyzer blips observed). **The rebuilt November 26 `2.8` sensor binary (`wlc_sensor.bin` `6f277e01…`) has build, static and source verification only — it has not been flashed to a physical 2.8-inch board yet.**
- **Never tried on real hardware:** independent physical finger-tap QA on the November 26 bundles, AirHORN RF workflows on the 1.69-inch board, calibrated RF output power or pulse timing, actual access-point DFS radar detection, 802.11mc FTM ranging, sustained multi-hour / reconnect runs, iOS BLE against the November 26 touch sensor builds, or Zigbee / Thread (not compiled into touch images).

See [`docs/experimental-c5.md`](../../docs/experimental-c5.md) for the full release log.

## Licence

**C5 touch** ships two separate application binaries in separate flash partitions:

- **`wlc_sensor.bin` (`ota_1`, `firmware/wlc_sensor/`):** **GPL-3.0-or-later** — see [`firmware/wlc_sensor/LICENSE`](firmware/wlc_sensor/LICENSE) and [`firmware/wlc_sensor/NOTICE`](firmware/wlc_sensor/NOTICE). Combines ESPARGOS `esp-sdr` (GPL-3.0) with generated sniffer code and pinned SDK libraries.
- **`wlc_touch.bin` (`ota_0`, `firmware/wlc_touch/`, `components/`, `third_party/`):** **MIT** project components ([`LICENSE`](../../LICENSE)) combined with **Apache-2.0 / MIT / BSD** third-party display and UI libraries (Waveshare 1.69" and 2.8" BSPs, Espressif `esp-brookesia`, LVGL, `pedrominatel/shtc3`; license files preserved under [`third_party/`](third_party/)). Does not link `esp-sdr`.

Complete corresponding source for both partitions is published in `c5-touch-source.tar.xz` plus the shared pinned SDK archive `c5-all-in-one-source.tar.xz` listed in [`touchscreen.json`](../../touchscreen.json).
