# Handheld case for the Waveshare 3.5 inch S3 board, two serial ports

A battery-powered case for a Waveshare ESP32-S3-Touch-LCD-3.5 and two MAX3232 modules: the touch screen on the front, USB-C at one end, two DB9 ports at the other. It is held sideways, with the DB9 ports on the left. A magnet ring in the back is meant to hold it to a rack.

**Not printed yet.** This is the December 29, 2026 design (R2.2), checked on the computer model only.

| Question | Answer |
|---|---|
| Printed? | No |
| Does the board fit? | Not tried with a real board. It fits in the computer model |
| Status | Our design, not tested yet |

![The closed case held sideways, and from the USB-C end](images/case-closed.png)

Held this way, CONSOLE 1 is the lower port and CONSOLE 2 the upper one. The BOOT, RST and PWR buttons are on the top edge.

## What it fits

- [Waveshare ESP32-S3-Touch-LCD-3.5](https://www.waveshare.com/esp32-s3-touch-lcd-3.5.htm), the bare board without a case. Its sizes come from [Waveshare's drawing and 3D file](https://www.waveshare.com/wiki/ESP32-S3-Touch-LCD-3.5), which are not included here.
- Two YL-97 MAX3232 modules with DB9, boards of about 31 × 26 mm, as in the [S3 console case](../s3-console-case/).
- One 103665 LiPo cell, 3.7 V, 3000 mAh, with a protection circuit. The model uses 68.2 × 35.8 × 9.9 mm. Measure yours.
- One magnet ring as sold for phone cases, 55.92 × 46.95 × 3.98 mm (outside, inside, thickness).

The case is 70.4 × 121.5 × 30.5 mm, and 71 mm wide with the buttons. The DB9 ports stick out another 4.5 mm. With everything inside it should weigh about 260 g (calculated).

## Files

| Part | To print | To edit |
|---|---|---|
| Back shell | [`stl/back-shell.stl`](stl/back-shell.stl) | [`step/back-shell.step`](step/back-shell.step) |
| Front cover | [`stl/front-cover.stl`](stl/front-cover.stl) | [`step/front-cover.step`](step/front-cover.step) |
| Battery tray | [`stl/battery-tray.stl`](stl/battery-tray.stl) | [`step/battery-tray.step`](step/battery-tray.step) |
| Screen carrier | [`stl/screen-carrier.stl`](stl/screen-carrier.stl) | [`step/screen-carrier.step`](step/screen-carrier.step) |

The STL files are already turned the right way for the print bed. The STEP files are in their assembled position and open in most CAD programs. [`source/`](source/) holds the text the parts were made from, in the Partdown format, with all sizes as named values. In it, `tub` is the back shell, `lid` the front cover and `divider` the screen carrier. To change the case, most people will want the STEP files.

## Print settings

PETG, 0.4 mm nozzle, 0.2 mm layers, 4 walls, 20 % gyroid infill, 5 top and 4 bottom layers. No supports and no brim. A slicer estimates about 76 g and 2 hours 20 minutes for all four parts.

- Print the back shell, battery tray and screen carrier first. Try the ring, battery, modules, screen board and a USB plug in them before you print the cover.
- The front cover prints with its screen side on the bed.
- The skin over the magnet ring is only 0.6 mm, three layers. A thicker one weakens the magnet.

## Screws and other parts

| Amount | Part | Where |
|---|---|---|
| 4 | M2.5 × 8 mm countersunk screw | Sides. The two at the USB end cut their own thread |
| 2 | M2.5 heat-set insert for a 3.5 mm hole, up to 4.4 mm long | Tabs of the front cover, DB9 end |
| 4 | M2 × 5 mm pan head screw | Screen board to screen carrier |
| 1 | Right-angle pin header, 2 × 9 pins, 2.54 mm | Screen board, pins 15 to 32 |

## Wiring

Straight jumper plugs do not fit under the screen board. Use the right-angle header: its long pins go into the board's socket, and the wires are soldered to the bent legs. The odd pins are the row at the edge of the board, and pin 1 is at the USB-C end.

| MAX3232 module | CONSOLE 1 | CONSOLE 2 |
|---|---|---|
| VCC, 3.3 V | Pin 31 | Pin 32 |
| GND | Pin 29 | Pin 30 |
| Data from the board to the module | GPIO17, pin 16 | GPIO47, pin 21 |
| Data from the module to the board | GPIO18, pin 18 | GPIO48, pin 23 |

- The firmware for this board uses the same GPIO numbers: [Waveshare ESP32-S3-Touch-LCD-3.5](../../boards/waveshare-s3-touch-lcd-3.5/README.md). It is in development.
- Do not fit a camera: it uses the same four data pins.
- **The pins on MAX3232 modules are not in the same order on every module, and that includes power and ground.** Plug each wire in by the label printed on your module: VCC, GND, TXD, RXD. Check VCC and GND twice before you switch on.
- A wiring picture follows when the order has been read off a real module.
- TX and RX are labelled differently from module to module. If no text arrives, swap the two data wires.
- Cut the wires to about 13 cm for CONSOLE 1 and 15 cm for CONSOLE 2.
- **Battery: compare + and − of the plug with the marks on the board before you connect it.** Plugs like this are often wired the other way round, and that can destroy the board or damage the battery. The lead needs about 62 mm.
- **The speaker socket takes the same plug.** In Waveshare's numbered picture the battery socket is 18, the speaker is 7.
- **Stay with it during the first charge.** Heat in the closed case was not tested. Never use a swollen or damaged cell.

## Assembly

1. Magnet ring into the back shell, strong side to the outside. Then the battery tray.
2. Battery into the tray, with its wires at the USB-C end.
3. Each MAX3232 module: back edge under the catch first, then lower the DB9 into its window. Plug in the wires.
4. Screw the screen board to the carrier. Hold it over the case, push in the header, then put the battery plug through the opening in the carrier.
5. Set the carrier onto its four pegs.
6. Front cover straight down, then the four side screws. Only 8 mm screws were checked against the boards and the battery.

## Not tested

- A real print, and the fit of any real part
- How well the magnet holds this weight
- The feel of the three printed buttons (PWR, RST, BOOT)
- Real wires in this space
- Wi-Fi and Bluetooth range with the battery and the magnet behind the board
- Heat while the battery charges in the closed case

On the computer, the closed case has no collisions, wires included, and every part has a clear way in. The smallest gaps are 0.2 mm between glass and cover, 0.3 mm at the buttons and 0.44 mm between circuit board and shell.

## Licence

The case (everything in this folder) is licensed under [Creative Commons Attribution 4.0 International](LICENSE) (CC BY 4.0). You may use, change, print and sell it if you give credit, for example:

> "WLAN Commander dual console case for the Waveshare 3.5 inch S3 board" by WLAN Geeks, <https://github.com/WiFivomFranMan/wlan-commander-esp32>, CC BY 4.0

The firmware in this repository has its own licences, see the [front page](../../README.md#licences-and-complete-corresponding-source).
