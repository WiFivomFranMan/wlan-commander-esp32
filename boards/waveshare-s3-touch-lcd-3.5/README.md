# Waveshare ESP32-S3-Touch-LCD-3.5

**State:** in development. We own one board and tested what the table below lists, on 29 December 2026. There is no released firmware for it: you build it yourself.

A serial console with its own screen: status, pairing code, port settings, and a live view of the serial line in 80 columns. It is held sideways. If the picture is the wrong way up for you, turn it under **More › Display and sound › Turn the screen**.

![Live view](screen-live-view.png)

The pictures are copied from the firmware's memory, with a made-up name and a made-up switch.

| | |
|---|---|
| Chip, flash, PSRAM | ESP32-S3R8, 16 MB flash, 8 MB PSRAM |
| Display and touch chip | 3.5 inch IPS, 320 x 480, ST7796 on SPI; FT6336 touch |
| Power, battery | USB-C, AXP2101 charger, battery socket 1.25 mm (3.7 V lithium) |
| Documents | [Waveshare wiki with schematic](https://www.waveshare.com/wiki/ESP32-S3-Touch-LCD-3.5) |

**Not for the 3.5B.** That model has another display chip (AXS15231B) and needs another driver.

## Wiring

The 2x16 header has 3.3 V levels. For RS-232, put a MAX3232 module between the header and the DB9 plug, and supply it with **3.3 V**, not 5 V.

| Signal | Pin | Header pin | Goes to |
|---|---|---|---|
| Serial port 1 TX | GPIO17 | 16 | MAX3232 no. 1, TTL input |
| Serial port 1 RX | GPIO18 | 18 | MAX3232 no. 1, TTL output |
| Serial port 2 TX | GPIO47 | 21 | MAX3232 no. 2, TTL input |
| Serial port 2 RX | GPIO48 | 23 | MAX3232 no. 2, TTL output |
| GND | | 29, 30 | both modules |
| 3.3 V | | 31, 32 | both modules |

- **Leave the camera connector empty.** All these pins are shared with it.
- **Hardware flow control** is off by default. Switching it on for port 1 switches port 2 off. It uses GPIO40 (RTS, header pin 11) and GPIO41 (CTS, pin 13), which the case below does not reach.
- **Do not connect anything to GPIO0** (header pin 20). It is the BOOT button, and holding it low for 10 seconds erases all settings.
- **The USB-C port gives no power.** A USB console cable would need its own 5 V.
- **Battery:** check the polarity of the plug before you connect it. There is no standard for this connector. **The speaker socket takes the same plug.** In Waveshare's numbered picture the battery socket is 18, the speaker is 7. The firmware charges with 200 mA, up to 4.1 V.

## Build and flash

```sh
./firmware/wlc_admin_console/build.sh waveshare-s3-3.5
```

This needs `lvgl@9.5.0` in addition to the libraries of the [S3 console](../../firmware/wlc_admin_console/README.md#build).

**Save the maker's firmware first**, for example with `esptool read-flash 0 0x1000000 factory.bin`. If a long read breaks off, read smaller pieces.

**Download mode:** hold BOOT, press and release RESET, then release BOOT. To go back, write the saved file to address 0.

## Tried on the real board

| What | Result |
|---|---|
| First setup over USB | Works over the USB serial port. A second setup without the BOOT button is refused |
| USB network | An earlier build came up on a computer and gave it an address. SSH over it was not tried |
| Serial port 1 | 320,000 characters at 115200 baud, joined to itself inside the chip, with the live view open: 0.1 % were missing. Not tried with a cable |
| Serial port 2 | GPIO47 and 48 can be driven and read. No data sent yet |
| Display | The driver starts and the firmware draws its pages. Colours and sharpness on the glass: not checked yet |
| Touch | The touch chip answers. Only simulated taps so far |
| Battery | The power chip reports a level and charging. Running from the battery: not tried |

**Not tried:** Bluetooth with the app, SSH, Wi-Fi, a real serial cable or MAX3232, sound, the PWR button, turning the screen, updating over an older version.

**Who can read the live view:** on a board that is set up it is off at first. The setting `live_view` is `off`, `pin` (4 to 8 digits) or `open`, and is changed after a sign-in, over SSH or Bluetooth with `stage_config`. The apps have no switch for it yet. It keeps people at the screen from reading along. It does not protect against somebody who can press BOOT and connect a cable: they can read the log on the board, or add a login key of their own. On a board that is not set up, anybody at the screen can read the last 400 lines of each serial port. The lines are gone after a restart; the log on the board stays.

**Known problems:**

- The board restarted by itself twice under constant serial load during development. It has not happened since the log is written in larger pieces. The main task also had little stack left on boards with a screen; it now has twice as much. Which of the two was the cause is not proven.
- At full load a few characters are lost, probably while the log is being written to flash.

## Case

[hardware/waveshare-s3-touch-lcd-3.5-case](../../hardware/waveshare-s3-touch-lcd-3.5-case/), for the board, two MAX3232 modules and a battery. Not printed yet.

## Credits

The touch screen interface was written by [slientnight](https://github.com/slientnight) for the LCDwiki boards.
