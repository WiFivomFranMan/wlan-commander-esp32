# WLAN Commander — ESP32-C5 sniffer

Firmware that turns an ESP32-C5 devkit into a 2.4 / 5 GHz management-frame sensor for
[WLAN Commander](https://wlancommander.com/), talking to the app over Bluetooth LE.

**Flash it from a browser: <https://wlancommander.com/sensors/esp32-c5/flash/>**
(desktop Chrome or Edge — Web Serial exists nowhere else.)

Current guide: https://wlancommander.com/sensors/esp32-c5/

The old GitHub Pages guide redirects to the current site. Firmware, manifest and OTA URLs
remain available for existing devices and integrations.

## Current firmware channels

| Channel / model | Firmware | Use |
|---|---|---|
| Experimental screenless C5 · 8 MB | WLAN Commander C5 All-in-One 2026.12.23 | Browser default: Wi-Fi scanning over Bluetooth, USB spectrum, approved RF tools. No Zigbee or Thread |
| Touch-LCD-2.8 · 32 MB | October 28 launcher + November 26 sensor | HS2.0 Passpoint, finite radar repeat and one-tap attenuation presets |
| Touch-LCD-1.69 · 16 MB | October 28 launcher + November 26 sensor | Same features; basic BLE scan/Stop observed on one board; full QA pending |
| Stable screenless C5 sniffer · 4/8 MB | `2026.12.23+ba478e1` | Wi-Fi scanning over Bluetooth, plus listening for Zigbee and Thread; explicit browser option |

[November 26 touchscreen prerelease, image ZIPs, signatures and complete source](https://github.com/WiFivomFranMan/wlan-commander-esp32/releases/tag/c5-touch-2026.11.26-9b539ed).

The December 23 screenless all-in-one replaces the November 26 build. USB spectrum is faster (about 313 spectra per second instead of 207 at 256 bins, 166 instead of 130 at 512 bins, on 2.4 GHz), and the board no longer hangs when a flashing program asks for download mode. A board still running an older all-in-one can hang one last time while taking this update: hold BOOT, tap RESET, and flash. It has no Zigbee or Thread listening. December 23 check on one 8 MB board, driven by a computer with no phone: flashing the exact published files with every region's digest verified after writing, 10 of 10 entries to download mode, complete USB spectrum sweeps on 2.4 and 5 GHz, four rounds of spectrum followed by Wi-Fi capture over Bluetooth, and five minutes of continuous Wi-Fi capture over Bluetooth. Not checked with this build: a phone or the app, the RF tools, ranging, reconnects, runs longer than five minutes, or a second board. Touchscreen images are unchanged.

November 26 bundles retain the October 28 launcher and boot regions and replace the sensor slots with the rx5 BLE forwarding fix and product/version identity. The November 26 all-in-one was rebuilt too and has since been replaced by the December 23 build. November 27 limited hardware checks: one 8 MB screenless board and one Touch-LCD-1.69 board flashed the exact published regions with independent readback verification. Pixel 6 Pro / Android 16 / app build 170 received BLE AP/client results on channels 6 and 36 and stopped both boards; USB status independently confirmed Stop. The 1.69 launcher framebuffer and software Sensor navigation were checked. These observations do not qualify physical touch, RF tools, ranging, sustained operation, reconnect or combined-device topologies. The 2.8-inch November sensor slot remains hardware QA pending.
[Current installation and qualification](docs/experimental-c5.md) ·
[Touchscreen source](firmware/c5_touch/) · [Publication runbook](docs/publishing.md).

The all-in-one remains experimental and GPL-3.0-or-later. Earlier images had sixteen screenless-board flash checks and 2.8-inch launcher screenshot/tap checks. Those historical results do not qualify the new November 26 sensor binaries. The 1.69-inch has the limited November 27 observations above; full qualification is pending. The web installer supports ESP32-C5 only, checks flash capacity and hashes, and uses model-specific layouts. Download both corresponding-source archives to rebuild touchscreen applications with the exact shared SDK dependencies. No GitHub Actions are used.

Touchscreen Passpoint matches the WFA HS2.0 vendor IE by default. Enable **Include Interworking-only** for 802.11u Interworking advertisements. An advertised IE is not proof of successful service authentication. AirHORN requires a signed device approval and per-session shielding acknowledgement.

The stable sniffer was updated on December 23, 2026 to `2026.12.23+ba478e1`. It can now also listen for Zigbee and Thread networks (IEEE 802.15.4, channels 11 to 26), which needs WLAN Commander build 186 or later. The board has one 2.4 GHz radio, so Wi-Fi scanning stops while it listens. The listener is built to receive only.

December 23 check on one 8 MB board (chip revision 1.0), driven by a computer with no phone: the exact four published files were flashed and read back identical; 12 minutes of Wi-Fi scanning over Bluetooth on 2.4 and 5 GHz captured about 51,700 frames with none dropped by a full queue and no gap over 1 second; 10 minutes of listening on channel 25 received 914 frames from 8 nearby networks with none dropped and no radio errors; listening stopped by itself after the Bluetooth link closed; Wi-Fi scanning then started again on both bands without unplugging the board. Not checked with this build: a phone or the app, a known Thread network, a 4 MB board, a second board, a second receiver to confirm that the board sends nothing while it listens, or how many Zigbee and Thread frames it misses while Bluetooth shares the radio.

Boards still running September firmware (`2026.09.07+1876915`) should be reflashed: after a few minutes of capture they stop forwarding frames to the phone. The WLAN Commander app says so on the board's device page. Earlier files stay published at their original paths. Stable files: `manifest.json`, `ota.json`, `firmware/2026.12.23+ba478e1/`, source `wlc_sniffer.ino` + `wlc_rx_contract.h` + `wlc_ieee802154.h`.

## What it does

Promiscuous capture on 2.4 and 5 GHz at 20 or 40 MHz. Every management and control frame is
wrapped in a synthesized radiotap header and streamed to the phone as a BLE GATT notification,
where the app parses it like any other capture source.

It also sends GAS/ANQP queries to Passpoint APs and captures the replies — the same
pre-association query a phone makes before joining a hotspot. That is what fills in NAI realms,
roaming consortiums, domains and venue names.

**It boots idle.** No promiscuous mode, no hopping, no transmission — BLE advertising only —
until the app sends `0x04 SET_RUN 1`. Subscribing to the frame characteristic starts nothing.
If the phone goes away for 15 seconds the board stops itself, so a crash, a flat battery or
walking out of range leaves nothing running.

ANQP querying is off by default and additionally requires `run=1`: `run=0` means no
transmission under any setting.

## Which board

Any ESP32-C5 devkit with a USB data connection works. Two worth naming:

| Board | Flash | |
|---|---|---|
| [Seeed XIAO ESP32-C5](https://www.seeedstudio.com/Seeed-Studio-XIAO-ESP32C5-p-6609.html) | 8 MB + 8 MB PSRAM | developed and tested on this |
| [M5Stack Stamp-C5](https://docs.m5stack.com/en/core/Stamp-C5) | 4 MB | runs this image, with nothing spare |

**Check the flash size before buying** — C5 boards ship as either 4 MB or 8 MB and listings do
not always say so plainly. This image is built for a 4 MB layout and runs on both: the sketch
is 1.33 MB in a 1.92 MB app slot (~71%), with a second slot the same size for updates. A 4 MB
board is not a mistake. It is close to full, though, so 8 MB is the better choice if you are
buying now.

## Flashing by hand

```
esptool --port /dev/cu.usbmodemXXXX --no-stub write-flash \
  --flash-mode dio --flash-freq 80m --flash-size 4MB \
  0x2000  firmware/2026.12.23+ba478e1/wlc_sniffer.ino.bootloader.bin \
  0x8000  firmware/2026.12.23+ba478e1/wlc_sniffer.ino.partitions.bin \
  0xe000  firmware/2026.12.23+ba478e1/boot_app0.bin \
  0x10000 firmware/2026.12.23+ba478e1/wlc_sniffer.ino.bin
```

`--no-stub` is deliberate: on the boards tested here the stub loader often fails to start, and
the failure reads as a dead board rather than a flashing problem.

**These boards accept about one flashing session per USB enumeration.** If an attempt fails
partway, unplug and replug before retrying rather than hammering a wedged port. A board that is
silent or boot-looping needs **BOOT** held while plugging in (or BOOT held and **RESET**
tapped) to force ROM download mode — and BOOT released afterwards, or it will write the image
and then sit in download mode instead of running it.

## Verifying

A flashed board advertises over BLE as `WLC C5 SNIFFER` and prints a status line on serial
every two seconds. Freshly flashed, idle:

```
run=0 poke=0 filt=3 width=0 cap=0 fwd=0 ... 2.4=0 5G=0 ch=1 sub=0
```

`run=0`, `cap=0` and `2.4=0 5G=0` together mean it has captured nothing and transmitted
nothing — which is what a board should look like before anyone asks it to work.

## Building

Arduino CLI, with the partition scheme that matters:

```
arduino-cli compile \
  --fqbn "esp32:esp32:esp32c5:PartitionScheme=min_spiffs,CDCOnBoot=cdc,DebugLevel=none" \
  --output-dir build .
```

The default partition scheme gives the app 1,310,720 bytes and this sketch does not fit —
it links at ~1.39 MB and needs `min_spiffs`, which gives 1,966,080.

Requires the `esp32` core (3.3.x) and NimBLE-Arduino.

## Licence and lineage

MIT — see [LICENSE](LICENSE).

The dual-band C5 capture recipe is borrowed from CodeHedge's
[ESP32DualBandWardriver](https://github.com/CodeHedge/ESP32DualBandWardriver), MIT. The sniffer
itself, the BLE protocol, the fragmentation scheme and the ANQP work are this project's.
