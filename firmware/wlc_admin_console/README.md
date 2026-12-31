# S3 console (`firmware/wlc_admin_console`)

Out-of-band (OOB) serial console server, USB-C multi-cable multiplexer, Bluetooth LE 5.0 / Wi-Fi / 802.1X / ESP-NOW mesh bridge, and crash-cart HID KVM firmware for **ESP32-S3 N16R8**. It is a serial console server for switches, routers and servers — not a Wi-Fi packet sniffer.

> **This source is ahead of the released firmware.** Released is [`2026.12.19+dev0006`](https://github.com/WiFivomFranMan/wlan-commander-esp32/releases/tag/s3-console-2026.12.19-dev0006), built from commit `86a0cab`. In work here, and **not in the released firmware yet**: the web page over HTTPS, the lock of the screen, the item `v` in the SSH menu, and changes to USB console cables, the USB network and the use of memory. [What was tried with it](#in-work-not-released) is listed below. To install a board, use the released firmware.

## What it does

- **RF-silent unprovisioned boot:** unprovisioned boards keep Wi-Fi completely off (no open SoftAP, no SSH, no web page). Only physical USB control (`WLCINFO?` / `WLC_CTL <json>`) and authenticated BLE discovery run until provisioned.
- **RS-232 and USB serial bridging** over Bluetooth LE (`WLC-BLE-FRAG-v1` framed GATT characteristics `…0002` console, `…0003` status, `…0004` control) and SSHv2 (`curve25519-sha256`, `ssh-ed25519`, `chacha20-poly1305@openssh.com`, `aes256-ctr` / `aes128-ctr`, RFC 4335 `break`, interactive `Ctrl-]` port switcher, and `exec` contracts for `picocom --baud <baud> -- '<path>'` and `wlc-console-ctl`).
- **Three USB-OTG Port 2 roles on ESP32-S3:**
  - `otg_host_vcp` (recommended default): USB-OTG host with hub support for CDC-ACM, FTDI (`0x0403`), CP210x (`0x10C4`), CH34x (`0x1A86`) and PL2303 (`0x067B`) console cables exposed as `/dev/ttyUSB0`..`/dev/ttyUSB7`.
  - `device_composite`: TinyUSB `CDC-NCM` wired Ethernet (`198.18.42.1/24`, DHCP `198.18.42.2..10`) + `CDC-ACM` serial for phones and laptops.
  - `device_hid_kvm`: `USBHIDKeyboard` + `CDC-ACM` for BIOS / GRUB keystroke injection (`hid_type`).
- **Dual security tiers:** `high_permanent` (`ssh-ed25519` public keys only; passwords and web terminal off) or `gobag_rescue` (Ed25519 keys + salted `PBKDF2-HMAC-SHA256` `admin` password + optional 6–8 digit `smarthands` PIN + web page).
- **90-second transactional `Commit-Confirm`** (`stage_config` / `confirm_config` automatic rollback to `cfg_known_good`) and **10-second `BOOT` anti-theft wipe** (clears NVS keys/settings and the `LittleFS` flight-recorder log; guarded against pins held low at power-up; short `<2.5 s` press opens a 60 s USB re-provisioning window).

### Status line (`WLCINFO?` and BLE `…0003`)

```text
fw=dev0006 product=esp32-s3-console version=2026.12.19+dev0006 serial=001122334455 mode=usb_ble sec=high_permanent prov=1 ports=2 mesh=0 pending_confirm=0 log_bytes=0
```

`prov=1` marks a provisioned board so the browser installer warns before a full flash erase deletes NVS host keys and settings.

## Boards

Primary target: **Hosyond / Espressif ESP32-S3-DevKitC-1 N16R8** (16 MB flash, 8 MB octal PSRAM, dual USB-C ports marked `UART`/`COM` and `OTG`/`USB`), optionally paired with a **3.3 V MAX3232 RS-232 DB9 module** (never power MAX3232 from 5 V). An unshipped ESP32-C5 MAX3232 build target also compiles from the same tree.

### ESP32-S3 N16R8 pinout

| Function | GPIO / Interface | Notes |
|---|---|---|
| Onboard RGB locator LED | `GPIO 48` | WS2812 (`stealth_led` turns it off except during `identify`) |
| Physical `BOOT` button | `GPIO 0` | Active-low; `<2.5 s` = 60 s USB unlock, `>=10 s` = NVS + log wipe (armed only after 200 ms released after boot) |
| USB-UART0 (Bridge USB-C) | `TX=GPIO 43`, `RX=GPIO 44` | 115200 baud flashing and `WLCINFO?` / `WLC_CTL <json>` |
| Native USB-OTG (OTG USB-C) | `D-=GPIO 19`, `D+=GPIO 20` | `otg_host_vcp`, `device_composite`, or `device_hid_kvm` |
| `/dev/ttyS1` (MAX3232 #1) | `TX=GPIO 17` -> `T1IN`, `RX=GPIO 18` <- `R1OUT` | Optional RTS=`GPIO 15`, CTS=`GPIO 16` when `uart1_hw_flow=true`; DB9 Pin 3/2 + GND Pin 5 (Cisco RJ45 Pin 6/3 + GND 4&5) |
| `/dev/ttyS2` (MAX3232 #2) | `TX=GPIO 15`, `RX=GPIO 16` | Enabled automatically when `uart1_hw_flow=false` |

*(For the unshipped ESP32-C5 target: LED `GPIO 27`, `BOOT` `GPIO 28`, USB-Serial-JTAG `GPIO 13/14`, UART1 `TX=GPIO 5` / `RX=GPIO 4`.)*

## Install

### Browser USB installer and provisioner (recommended)

Open <https://wlancommander.com/sensors/esp32-s3/flash/> in desktop Chrome or Edge:

1. Connect a USB data cable to the **UART** (or **OTG**) USB-C port, click **Connect & flash**, and install the four partitions (`bootloader.bin` at `0x0`, `partitions.bin` at `0x8000`, `boot_app0.bin` at `0xe000`, `wlc_admin_console.bin` at `0x10000`). The installer rejects non-S3 chips and boards with less than 16 MB flash (`0x18`).
2. Under **2. Provision & 3-Pack Mesh Wizard**, choose the deployment mode, OTG role, security tier and Ed25519 public key, click **Connect WebSerial & Provision Node**, and save the `.wlc-console.json` bundle or scan the pairing QR code in the WLAN Commander app.

Android phones can also provision a flashed board over a USB-C cable (**Devices › + › Console › Set up a new console**). Full setup, app, PCAPAI and SSH usage: <https://wlancommander.com/guides/serial-console/>.

## Build

Requires [Arduino CLI](https://arduino.github.io/arduino-cli/), `esp32:esp32@3.3.11` and `NimBLE-Arduino@2.5.1`.

```sh
# Build ESP32-S3 (16 MB flash + OPI PSRAM) and/or ESP32-C5 via helper script:
./firmware/wlc_admin_console/build.sh s3
./firmware/wlc_admin_console/build.sh all

# Run host unit + real OpenSSH integration tests (on an owned build/test machine):
./tests/host_console_tests/run_tests.sh
```

Boards with a touch screen have their own targets and need `lvgl@9.5.0`: see [boards](../../boards/README.md).

`build.sh` writes no folder or user names of the build computer into the image, and the same source, revision, build time and tool versions give the same bytes in any folder. It takes the revision and build time from git, or from the file `SOURCE_REVISION` in a source archive.

## The menu in an SSH session

Press **Ctrl-]**, then one key. The item `v`, and the names of the ports in the welcome lines, are in this source but not in `2026.12.19+dev0006` yet.

| Key | What it does |
|---|---|
| `1` to `9` | Switch to that port. The welcome lines name the ports |
| `b` | Send a break of 250 ms |
| `l` | Show the end of the log. In this source only for the owner; in `2026.12.19+dev0006` also for a helper |
| `i` | Blink the light for 10 seconds |
| `v` | In work: lock of the board's screen: a new PIN, or no lock. Only on boards with a screen, and only for the owner |
| `q` | End the session |
| Ctrl-] again | Send Ctrl-] itself to the equipment |

## The web page (in work)

The released firmware has an older, plain page without encryption. This describes the new one.

`https://` and the board's address: `198.18.42.1` over USB, `192.168.4.1` on its own hotspot, or its address on your Wi-Fi. It needs an admin password or a helper PIN, so it is only there with the security level `gobag_rescue` and `web_console_enabled`. It loads nothing from the internet. The ESP32-C5 build has no web page: its program memory is too small for it.

- **Ports** are tabs. You type straight into the terminal; colours and cursor keys work, also on a phone.
- **Speed** shows what the port really uses. A change holds until the board restarts, or for good.
- **Settings**, for the owner: the lock of the screen, the name, speeds after a restart, passwords. They are kept at once and do not cut a connection. A change of the Wi-Fi or the USB mode is not offered here.
- **A helper** uses the ports.

**Your browser warns you the first time.** The board makes its certificate itself, because no public authority gives one to a board without a public address. The connection is encrypted all the same. To be sure that it is your board, compare the SHA-256 fingerprint in the browser's certificate view with the one the board tells:

- on its screen: More > Device info
- with SSH: `ssh admin@<address> "wlc-console-ctl '{\"cmd\":\"info\"}'"`, field `web_certificate_sha256`

The certificate stays the same until the board is wiped. Without encryption (`http://`) the board only sends the browser to the encrypted page and takes no password there.

Up to three pages can be open at once. After changing a file below `web/`, run `scripts/make_web_assets.py`.

## State and what was tested on real hardware

**State:** Beta (`2026.12.19+dev0006`). Live on `wlancommander.com` (`/sensors/esp32-s3/flash/`, `/firmware/esp32-s3/2026.12.19-dev0006/`, and `releases.json` under `esp32-s3-console`), and as a [GitHub release](https://github.com/WiFivomFranMan/wlan-commander-esp32/releases/tag/s3-console-2026.12.19-dev0006) with its source archive.

It is built from commit `86a0cab`. There is no released firmware for boards with a screen.

*(An open branch, `feature/console-auto-baud`, contains work-in-progress serial line-speed detection and is not merged or reviewed.)*

**Known problems of the released firmware `2026.12.19+dev0006`:**

- The network over the USB cable can stop when many connections run at once. A restart helps. Use one connection at a time over the cable.
- The board's own web page is not encrypted. It is on if *Allow a console page in the browser* was ticked in the setup. Open it only over the cable or the board's hotspot, not in a network you share with others.
- A helper with the PIN can also read the board's log, which keeps what the serial ports received. If you do not want that, set no helper PIN.

- **Tested on real ESP32-S3 N16R8 hardware:**
  - Bluetooth LE from an Android phone: provisioning/settings changes, port settings, flight-recorder log, and reaching a live server console login prompt.
  - Wired USB-C (`device_composite` CDC-NCM), SSH at `198.18.42.1` from a computer, with an earlier version.
  - Rescue SoftAP hotspot, SSH at `192.168.4.1` from a computer, three sessions at once.
  - The Android app over the hotspot (from an emulator): pairing file, ports, typing, saving a setting.
  - Update from `dev0004` and back; the setup page from an empty board to the pairing file; the undo of a change after 90 seconds; admin password and helper PIN.
  - Boot-button power-up hold guard (`WLC_BOOT_HELD_AT_POWERUP`) and `prov=0/1` status reporting.
- **Tested on host simulation (`tests/host_console_tests` and `web-installer/tests`):** all firmware unit and OpenSSH integration checks (including `Ctrl-]` menu, `exec picocom --baud ...`, `WLC-BLE-FRAG-v1` reassembly, and WebSerial provisioning contract).
- **Never tried on real hardware:**
  - iPhone and iPad app connection against a physical console board.
  - Joining an existing 2.4 GHz Wi-Fi LAN (`lan_oob`) and 802.1X EAP authentication.
  - Multi-board ESP-NOW linked mesh (`mesh`).
  - USB-OTG Host VCP mode (`otg_host_vcp`) with real USB-to-serial cables or USB hubs.
  - Crash-cart USB HID keyboard injection (`device_hid_kvm`).
  - The ESP32-C5 MAX3232 console build target.

### In work, not released

- **Tried on one ESP32-S3 N16R8:** the web page in Chrome, in the size of a computer and of a phone; 40 minutes with web pages, SSH sessions and settings coming and going, without a restart or a failed request.
- **Tried on the board with a screen:** the USB network under load. An early run stopped the network or restarted the board; the last run of two and a half minutes did not. In that run the serial port over USB fell silent, and the reason is not known yet.
- **Only checked with a simulation:** the lock of the screen.
- **Not tried:** Safari and a real iPhone, a real USB console cable, a long run over the USB network.

## Licence

The project's own source is **MIT**, see [`LICENSE`](../../LICENSE). The built image also contains third-party code under other licences, among them the Arduino core for ESP32 (**LGPL-2.1-or-later**): see [`THIRD-PARTY-NOTICES.txt`](THIRD-PARTY-NOTICES.txt).
