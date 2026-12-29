# ES3C35P (3.5" ESP32-S3 touch board) hardware notes

Board: LCDWiki / Hosyond ES3C35P (with speaker) and ES3C35P-NS (no speaker). Sources: the [LCDWiki page](https://www.lcdwiki.com/3.5inch_ESP32-S3_Display) and Xiaozhi's open board file `main/boards/lcdwiki-es3c35p` in [78/xiaozhi-esp32](https://github.com/78/xiaozhi-esp32). Not yet checked against a real board by this project.

Module: ESP32-S3 N16R8 (16 MB flash, 8 MB OPI PSRAM). Board size 54.5 x 101.5 x 10.5 mm. One USB-C port, wired to the chip's native USB.

## Pin map

| Function | GPIO |
|---|---|
| LCD (ST77922, QSPI) CS / CLK / D0 / D1 / D2 / D3 | 10 / 12 / 11 / 13 / 14 / 9 |
| LCD reset | shared with chip EN |
| Backlight (high = on) | 41 |
| Touch (built into the ST77922, I2C 0x55, 16-bit registers) SDA / SCL / RST / INT | 38 / 39 / 48 / 47 |
| Audio ES8311 on the same I2C bus; I2S MCLK / BCLK / WS / DOUT / DIN | 17 / 18 / 21 / 15 / 16 |
| Speaker amp enable (low = on) | 1 |
| RGB LED (WS2812) | 40 |
| microSD CLK / CMD / D0-D3 | 5 / 4 / 6, 7, 2, 3 |
| Battery voltage ADC | 8 |
| BOOT | 0 |
| UART0 header TX / RX | 43 / 44 |
| Free expansion header | 45, 46 |

Battery: 2-pin 1.25 mm connector, TP4054 charger, about 290 mA charge current. Check plug polarity before connecting.

## Panel notes (from Xiaozhi)

- The ST77922 needs x windows aligned to 4 pixels. The firmware rounds LVGL redraw areas and draws the calibration screens as one full-width image.
- The panel does not support swapping X and Y, so the UI is portrait only.
- Colour order is BGR. If red and blue look swapped, flip `rgb_order` in `firmware/wlc_admin_console/src/boards/lcdwiki_es3c35p/board.cpp`.
- The vendor init list sets pixel format register 0x3A to 0x01. The firmware keeps that value.

## Console firmware mapping (`-DWLC_BOARD_ES3C35P`)

| Console function | GPIO |
|---|---|
| `/dev/ttyS1` TX / RX (to MAX3232, 3.3 V) | 45 / 46 |
| `/dev/ttyS2` | not available (no free pins) |
| Hardware flow control | not available |
| Status LED | 40 |
| BOOT | 0 |

GPIO 45 and 46 are strapping pins. TX on 45 is an output only, so the MAX3232 never drives it at power-up. RX on 46 is fine for a normal boot, because GPIO 46 only matters together with BOOT held low.
