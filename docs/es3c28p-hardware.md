# ES3C28P (2.8" ESP32-S3 touch board) hardware notes

Board: Hosyond / LCDWiki ES3C28P (touch) and ES3N28P (no touch). Source: <https://www.lcdwiki.com/2.8inch_ESP32-S3_Display>. Pin data below is from that page and is not yet checked against the schematic or a real board.

Module: ESP32-S3 N16R8 (16 MB flash, 8 MB OPI PSRAM). Board size 50 x 86 x 10.6 mm (touch version). One USB-C port for power and download.

## Pin map

| Function | GPIO |
|---|---|
| LCD (ILI9341V, SPI) CS / DC / SCLK / MOSI / MISO / backlight | 10 / 46 / 12 / 11 / 13 / 45 |
| LCD reset | shared with chip EN |
| Touch (FT6336G) SDA / SCL / RST / INT | 16 / 15 / 18 / 17 |
| RGB LED (single wire) | 42 |
| microSD CLK / CMD / D0-D3 | 38 / 40 / 39, 41, 48, 47 |
| Audio I2S MCLK / BCLK / DOUT / DIN / LRCK, amp enable (low = on) | 4 / 5 / 8 / 6 / 7, 1 |
| Battery voltage ADC | 9 |
| BOOT | 0 |
| UART0 (4-pin header and USB path) TX / RX | 43 / 44 |
| Free expansion header | 2, 3, 14, 21 |

Battery: 2-pin 1.25 mm connector, TP4054 charger, about 290 mA charge current. Check plug polarity before connecting.

## Console firmware mapping (`-DWLC_BOARD_ES3C28P`)

The DevKitC pin map collides with this board (GPIO 15-18 are touch, GPIO 48 is SD data). The board build uses:

| Console function | GPIO |
|---|---|
| `/dev/ttyS1` TX / RX (to MAX3232 #1, 3.3 V) | 14 / 21 |
| `/dev/ttyS2` TX / RX (to MAX3232 #2, 3.3 V) | 2 / 3 |
| Hardware flow control | not available |
| Status LED | 42 |
| BOOT | 0 |

## Open questions

- Is the USB-C port native USB (GPIO 19/20) or behind a USB-UART chip? This decides whether `device_composite`, `device_hid_kvm` and `otg_host_vcp` can work.
- Does the single-wire RGB LED on GPIO 42 work with `neopixelWrite`?
- Do GPIO 2, 3, 14, 21 carry any strapping or boot behavior on this board?
- The display, touch, sound and battery drivers are in `firmware/wlc_admin_console/src/boards/lcdwiki_es3c28p/`.
