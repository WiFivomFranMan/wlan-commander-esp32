# C5 sniffer Bluetooth LE and IEEE 802.15.4 wire protocol

Protocol and driver notes for [C5 sniffer](../firmware/wlc_sniffer/README.md) (`firmware/wlc_sniffer`). The WLAN Commander core client lives in `core/src/wifi/c5_sensor.rs`.

## Idle-boot and receive payload contract

**The board boots idle.** It advertises over BLE as `WLC C5 SNIFFER` and does nothing else: no promiscuous mode, no channel hopping, no transmission. `0x04 SET_RUN 1` starts capture. Subscribing to the frame characteristic alone starts nothing; if the BLE link drops for 15 seconds, the board stops itself.

This firmware is qualified for ESP32-C5 Arduino 3.3.11 / ESP-IDF 5.5.5 (`rxcontract=2` in `wlc_rx_contract.h`):

- Hardware reports `dump_len == sig_len + 4`; simultaneous reference captures show the available MAC body is `sig_len - 4`. The firmware copies only that body and leaves the radiotap FCS-present flag clear.
- The rx5 backpressure guard protects the transmit-ring read cursor until each explicit peer notification handoff succeeds, retrying with bounded 4–64 ms backoff and an RTOS yield.
- The synthesized radiotap header reports receive channel and RSSI only; it omits fabricated PHY rate and modulation flags.
- Opening the board's USB serial port during a BLE run can reset the board even with DTR/RTS cleared; use the BLE status characteristic for live checks.

## GATT service and characteristics

Service UUID: `57574c43-0001-4a50-8000-0000c5000001`

| Characteristic | Properties | Carries |
|---|---|---|
| `…0002` | NOTIFY | Frames: `[u16 LE tag+length][payload]`, one or more records per notification |
| `…0003` | NOTIFY | Text status line (gated on `…0002` subscription; emitted even when `run=0`) |
| `…0004` | WRITE, WRITE_NR | Control opcodes (`0x01`–`0x0B`) |
| `…0005` | NOTIFY | 802.11mc FTM result (24-byte version 1 record) |

### Frame record tags on `…0002`

The top two bits of each record's 16-bit length word encode fragmentation; the low 14 bits are the payload byte count. A record is never split across notifications, and fragments own whole notifications. The notification budget comes from `getPeerMTU()` (`mtu=` on the status line).

| Tag | Meaning |
|---|---|
| `0x0000` | Complete frame in one record |
| `0x4000` | First fragment; payload begins with `u16 LE` total frame length |
| `0x8000` | Middle fragment |
| `0xc000` | Last fragment |

### Control opcodes on `…0004`

| Opcode | Payload | Effect |
|---|---|---|
| `0x01` SET_CHANNELS | `[0x01][ch]…` | Up to 40 channels (`1..=14` or `36..=177`; invalid bytes ignored). Default list: `1,6,11,36,40,44,48,149,153,157,161,165` at 300 ms dwell |
| `0x02` ADD_POKE | `[0x02]` + repeating `[6-byte BSSID][1-byte ch]` | Adds Passpoint ANQP targets (deduplicated, up to 24); transmitted via `esp_wifi_action_tx_req` so the MAC ACKs and captures replies |
| `0x03` SET_POKE_ENABLE | `[0x03][0 or 1]` | Defaults to `0`. Arms ANQP querying; requires `run=1` to transmit |
| `0x04` SET_RUN | `[0x04][0 or 1]` | Defaults to `0`. Starts or stops Wi-Fi promiscuous capture (and `0x04 0` also stops 802.15.4 listening) |
| `0x05` SET_FILTER | `[0x05][u32 LE mask]` | `esp_wifi_set_promiscuous_filter` mask; defaults to `MGMT\|CTRL` (`0x03`) |
| `0x06` SET_WIDTH | `[0x06][0, 1 or 2]` | `0` = HT20, `1` = HT40 above, `2` = HT40 below (40 MHz is the C5 ceiling) |
| `0x07` FTM_START | `[0x07][u16 req LE][6-byte BSSID][ch]` | Starts one 802.11mc initiator session while capture is stopped (`128` if busy) |
| `0x08` FTM_CANCEL | `[0x08][u16 req LE]` | Cancels the matching FTM session |
| `0x0A` ZIGBEE_PLAN | `[0x0A][u16 LE dwell ms][ch]…` | 1–16 IEEE 802.15.4 channels (`11..=26`), dwell `20..=60000` ms; any invalid byte rejects the whole write |
| `0x0B` ZIGBEE_RUN | `[0x0B][0 or 1]` | Starts or stops receive-only IEEE 802.15.4 listening |

## IEEE 802.15.4 (Zigbee and Thread) listening

Implemented in `wlc_ieee802154.h` (compiled into **C5 sniffer** only; **C5 all-in-one** and **C5 touch** omit it).

- **Replaces Wi-Fi capture while running:** the C5 shares one 2.4 GHz radio front end. `0x0B 1` stops Wi-Fi and listens on channels 11–26; `0x04 1` returns to Wi-Fi; `0x04 0` stops either mode.
- **Receive-only:** `esp_ieee802154_set_promiscuous(true)` disables hardware auto-ACK before `esp_ieee802154_receive()`. Both transmitter registers are checked before accepting frames and on every status line (`zack=0`; any non-zero value shuts the radio down with `zerr=3`).
- **Record layout on `…0002`:** starts with `0xE1` (radiotap Wi-Fi records start with `0x00`), header length `21` bytes (`0xE1`, header length, kind `1`, flags bit 0 = CRC passed, channel `11..26`, signed RSSI dBm, LQI `0..255`, MAC length `1..125`, `u32 LE` sequence, `u64 LE` arrival microseconds, 1-byte run generation), followed by the MAC frame without FCS.

## Status line keys (`…0003` and USB serial)

Parse fields by `key=value`, never by position:

- **Control & capture:** `fw=` (short git SHA), `run=`, `poke=`, `filt=` (hex), `width=`, `ch=`, `chfail=`, `2.4=`, `5G=`, `cap=`, `fwd=`, `txok=`, `txrec=`, `sub=`, `mtu=`, `heap=`
- **Passpoint ANQP:** `pp=` (tracked targets), `poked=` (queries sent), `gasResp=` (all GAS replies heard), `gasMine=` (GAS replies addressed to this board)
- **Drops & backpressure:** `rdrop=` (ring full), `odrop=` (oversize > 1568 B), `bdrop=` (degenerate MTU), `ddrop=` (dedup), `nfail=` (NimBLE busy; frame retained and retried), `frag=`, `slotmax=`
- **802.15.4 mode (`sig=ieee802154`):** `zrun=`, `zgen=`, `zerr=`, `zch=`, `zn=`, `zdwell=`, `zrx=`, `zdrop=`, `zcrc=`, `zcut=` (cut off by BLE radio activity), `zlink=` (floor of radio time used by BLE, tenths of a percent), `zack=`

## Onboard RGB LED (`RGB_BUILTIN`)

- **Blue pulse (1 Hz):** powered and idle (`run=0`)
- **Green pulse (1 Hz):** Wi-Fi capture running (`run=1`)
- **Purple pulse (1 Hz):** Zigbee / Thread listening (`zrun=1`)
- **Bright flash:** Passpoint ANQP reply addressed to this board arrived

## Flashing recovery notes

- Identify multiple attached boards by USB serial number (`ioreg -r -c IOUSBHostDevice -l -w0 | grep -E '"USB Serial Number"|"IOCalloutDevice"'` on macOS), not by `/dev/cu.usbmodem*` port number.
- A silent board printing `boot:0x8 (DOWNLOAD(UART0/USB))` still has `BOOT` held low; release `BOOT` and tap `RESET`.
- On a board whose crystal offset causes long `esptool` app writes to fail mid-transfer while short commands (`chip-id`) succeed, split `wlc_sniffer.ino.bin` into 128 KiB chunks and write each chunk at `0x10000 + n * 0x20000` with `--no-stub`.
