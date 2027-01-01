# Handheld case for the Waveshare 3.5 inch S3 board, two serial ports

A battery-powered case for a Waveshare ESP32-S3-Touch-LCD-3.5 and two MAX3232 modules: the touch screen on the front, USB-C at one end, two DB9 ports at the other. It is held sideways, with the DB9 ports on the left. A magnet ring in the back is meant to hold it to a rack.

This is design R2.4, December 31, 2026. It is R2.3 with the PWR, RST and BOOT buttons set into a pocket in the side, so they are not pressed when the case lies on that side: [Changes from R2.3 to R2.4](#changes-from-r23-to-r24). R2.3 is R2.2 with heat-set inserts for all four closing screws, stronger insert tabs and a tie bar between the USB-end tabs: [Changes from R2.2 to R2.3](#changes-from-r22-to-r23). **R2.3 is printed and fits: the case closes with everything inside. The R2.4 back shell is printed: the case closes with everything inside, the recessed buttons work well, and lying on that side no longer presses them.** The R2.3 files are in [this folder as of December 31, 2026](https://github.com/WiFivomFranMan/wlan-commander-esp32/tree/733e9e6eb3ee53f17ca81c0f9d399ca76677ea8e/hardware/waveshare-s3-touch-lcd-3.5-case). The R2.2 files are in [this folder as of December 29, 2026](https://github.com/WiFivomFranMan/wlan-commander-esp32/tree/1c56d7158b0d5d8a7862fa104076fca0f3dee429/hardware/waveshare-s3-touch-lcd-3.5-case).

| Question | Answer |
|---|---|
| Printed? | R2.2 once. R2.3 twice: first with thinner USB-end necks and no tie bar, then the front cover as in these files. The tie bar printed cleanly with the supports set in the 3MF. R2.4: the back shell, once |
| Does the board fit? | The four heat-set inserts went into the R2.3 front cover without trouble, and the screen board sat in it. In the second print the USB-end tabs, with the thicker necks and the tie bar, work well, the case closes with everything inside, and a USB-C cable plugs in past the tie bar. The magnet holds the closed case on an iPhone and on a steel table leg, and the printed R2.3 buttons work well. With the R2.4 back shell the case closes with everything inside, the recessed buttons work well, and lying on the button side does not press them |
| Status | Our design, printed and fitted. The points under [Not tested](#not-tested) are still open |

![The closed case held sideways, and from the USB-C end](images/case-closed.png)

Held this way, CONSOLE 1 is the lower port and CONSOLE 2 the upper one. The BOOT, RST and PWR buttons are on the top edge.

## What it fits

- [Waveshare ESP32-S3-Touch-LCD-3.5](https://www.waveshare.com/esp32-s3-touch-lcd-3.5.htm), the bare board without a case. Its sizes come from [Waveshare's drawing and 3D file](https://www.waveshare.com/wiki/ESP32-S3-Touch-LCD-3.5), which are not included here.
- Two YL-97 MAX3232 modules with DB9, boards of about 31 × 26 mm, as in the [S3 console case](../s3-console-case/).
- One 103665 LiPo cell, 3.7 V, 3000 mAh, with a protection circuit. The model uses 68.2 × 35.8 × 9.9 mm. Measure yours.
- One magnet ring as sold for phone cases, 55.92 × 46.95 × 3.98 mm (outside, inside, thickness).

The case is 70.4 × 121.5 × 30.5 mm. The buttons do not stick out. The DB9 ports stick out another 4.5 mm. With everything inside it should weigh about 260 g (calculated).

## Files

| Part | To print | To edit |
|---|---|---|
| Back shell | [`stl/back-shell.stl`](stl/back-shell.stl) | [`step/back-shell.step`](step/back-shell.step) |
| Front cover | [`stl/front-cover.stl`](stl/front-cover.stl) | [`step/front-cover.step`](step/front-cover.step) |
| Battery tray | [`stl/battery-tray.stl`](stl/battery-tray.stl) | [`step/battery-tray.step`](step/battery-tray.step) |
| Screen carrier | [`stl/screen-carrier.stl`](stl/screen-carrier.stl) | [`step/screen-carrier.step`](step/screen-carrier.step) |

All four parts are also in one file, [`3mf/waveshare-s3-touch-lcd-3.5-case.3mf`](3mf/waveshare-s3-touch-lcd-3.5-case.3mf), laid out side by side for a 350 × 320 mm plate. It is not sliced and holds no printer or filament profile. Each part carries the print settings below (0.2 mm layers, 4 walls, 20 % gyroid infill, 5 top and 4 bottom layers, no brim, supports only under the front cover's tie bar) as per-object settings, so Bambu Studio applies them on top of the printer and PETG profile you pick; check them in the object list before you slice. The front cover also has a modifier, a part named Insert tab reinforcement, that prints its four insert tabs with 100 % infill and 6 walls, and a support enforcer named Tie bar supports. Bambu Studio's Project tab shows a link to this folder, the build guide (print notes, parts, wiring and assembly from this README), the licence and three pictures. Other slicers may read the modifier as a solid part, so use the STL files there.

The STL files are already turned the right way for the print bed. The STEP files are in their assembled position and open in most CAD programs. [`source/`](source/) holds the text the parts were made from, in the Partdown format, with all sizes as named values. In it, `tub` is the back shell, `lid` the front cover and `divider` the screen carrier. To change the case, most people will want the STEP files.

## Changes from R2.3 to R2.4

Made straight in the STL and STEP files of the back shell, with the same sizes written into `source/tub.part.txt` (not run through a Partdown compiler).

- **Recessed buttons.** In R2.3 the springy strips of PWR, RST and BOOT were the outer 1.2 mm of the side wall, and the pads on PWR and BOOT stood 0.8 mm proud. Laid on that side, the case rested on the buttons and pressed them; held for 4 s, PWR switches the board off. Now the strips are the inner 1.2 mm of the wall and the outer part is an open pocket, so the pad tops are 0.4 mm below the side (`button_thinning`, `stem`, `button_pads`). The strips are as thick and as long as before, and the stems end where they did, 0.3 mm from the switches.
- **A 0.16 mm bump removed** beside the right-hand USB-end screw hole in `stl/back-shell.stl`. It was left over from filling the old screw hole in R2.3. The STEP file did not have it.

Checked on the computer: the new buttons touch nothing. They keep 0.6 mm from the front cover, 1.66 mm from the screen carrier and, as before, 0.3 mm between stems and switches in Waveshare's 3D file.

## Changes from R2.2 to R2.3

These were made straight in the STL and STEP files, with the same sizes written into the source. The source was not run through a Partdown compiler afterwards.

- **Stronger DB9-end tabs (front cover).** The two insert tabs are 5.2 × 9.5 mm instead of 4.4 × 7 mm, with a gusset where each meets the cover (`db9_tabs`, `gusset_r` and `gusset_l` in `source/lid.part.txt`). The insert holes did not move.
- **Inserts at the USB end too.** In R2.2 the two USB-end screws cut their own thread in plastic blocks in the back shell, through thin tongues on the cover. Now all four screws go into heat-set inserts in the front cover. The blocks are gone, and the tongues became insert tabs that fill those corners (`usb_tabs`, `usb_necks`, `usb_links` and `usb_relief` in `source/lid.part.txt`). On the first R2.3 print the 1.6 mm neck that held each USB-end tab to the cover was too thin. Waveshare's 3D file shows room beside the screen there, so the neck is now 4.15 mm thick and reaches up into the cover's frame, and it runs on to join the cover's alignment rim. The tab's inner face moved 1 mm outward, so less of it hangs over the neck while printing. The USB-end screw holes moved 0.4 mm toward the screen and 0.6 mm lower (`screw_usb`, `screw_z_usb` in `source/tub.part.txt`).
- **Tie bar between the USB-end tabs (front cover).** A 5 mm deep bar joins the two USB-end tabs at their free ends, so they brace each other (`usb_tie`, `usb_tie_under` and `usb_plug_gap` in `source/lid.part.txt`). It stays below the LED and microphone holes. Over the USB-C plug it has a 14.8 mm wide gap, and under the plug it is 3 mm thicker.
- **Screw room behind every insert.** Each tab has a 2.9 mm hole behind its insert, because an 8 mm screw runs about 1 mm past a 4.4 mm insert.

Checked on the computer for these changes: the new tabs and the tie bar touch nothing. The tie bar keeps 0.4 mm from the back shell, 1.3 mm from the screen carrier, 2.8 mm from the screen board and clear of the USB-C plug's path. The USB-end tabs keep 0.2 mm from the back shell, 0.3 mm from the screen carrier, and 1.1 mm from the LCD panel and the glass in Waveshare's 3D file, the same as the old blocks. The plastic around the USB-end inserts is thinner than at the DB9 end: about 1.55 mm above and 1.15 to 1.35 mm at the sides.

## Print settings

PETG, 0.4 mm nozzle, 0.2 mm layers, 4 walls, 20 % gyroid infill, 5 top and 4 bottom layers. No brim. No supports, except under the front cover's tie bar. For R2.2 a slicer estimated about 76 g and 2 hours 20 minutes for all four parts.

- Print the back shell, battery tray and screen carrier first. Try the ring, battery, modules, screen board and a USB plug in them before you print the cover.
- The front cover prints with its screen side on the bed.
- The tie bar between the USB-end tabs spans about 53 mm between the tops of the tabs, so it needs supports. The 3MF sets this up: the front cover has tree supports set to manual, with a support enforcer named Tie bar supports under the bar, so no other part of the cover gets supports. From the STL files, add a support enforcer under the bar in your slicer.
- Print the four insert tabs of the front cover solid: 100 % infill and 6 walls. The 3MF does this with its modifier. From the STL files, add a modifier box around each tab in your slicer.
- The skin over the magnet ring is only 0.6 mm, three layers. A thicker one weakens the magnet.

## Screws and other parts

| Amount | Part | Where |
|---|---|---|
| 4 | M2.5 × 8 mm countersunk screw | Sides of the back shell, two at each end. All four go into inserts |
| 4 | M2.5 heat-set insert for a 3.5 mm hole, up to 4.4 mm long | Tabs of the front cover, two at each end |
| 4 | M2 × 5 mm pan head screw | Screen board to screen carrier |
| 1 | Right-angle pin header, 2 × 9 pins, 2.54 mm | Screen board, pins 15 to 32 |

In total that is 8 screws (4 × M2.5 × 8 countersunk, 4 × M2 × 5 pan head) and 4 heat-set inserts. R2.2 needed only 2 inserts, because the two USB-end screws cut their own thread in plastic. Setting the inserts needs a soldering iron, ideally with an M2.5 insert tip.

## Wiring

Straight jumper plugs do not fit under the screen board. Use the right-angle header: its long pins go into the board's socket, and the wires are soldered to the bent legs. The odd pins are the row at the edge of the board, and pin 1 is at the USB-C end.

| MAX3232 module | CONSOLE 1 | CONSOLE 2 |
|---|---|---|
| VCC, 3.3 V | Pin 31 | Pin 32 |
| GND | Pin 29 | Pin 30 |
| Data from the board to the module | GPIO17, pin 16 | GPIO47, pin 21 |
| Data from the module to the board | GPIO18, pin 18 | GPIO48, pin 23 |

![The board's 2 × 16 header: pin 1 at the USB-C end, odd pins along the board edge](images/header-pinout.png)

The picture is drawn from [Waveshare's schematic](https://www.waveshare.com/wiki/ESP32-S3-Touch-LCD-3.5) (header J8) and the [board's README](../../boards/waveshare-s3-touch-lcd-3.5/README.md). The serial ports, power and ground were used on a real board. The pins marked free and the two log pins (GPIO43 and GPIO44) are read off the schematic only.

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

First press the four heat-set inserts into the front cover's tabs, from the outer face of each tab, with the cover lying screen side down.

1. Magnet ring into the back shell, strong side to the outside. Then the battery tray.
2. Battery into the tray, with its wires at the USB-C end.
3. Each MAX3232 module: back edge under the catch first, then lower the DB9 into its window. Plug in the wires.
4. Screw the screen board to the carrier. Hold it over the case, push in the header, then put the battery plug through the opening in the carrier.
5. Set the carrier onto its four pegs.
6. Front cover straight down, then the four side screws. Only 8 mm screws were checked against the boards and the battery.

## Not tested

- Real wires in this space
- Wi-Fi and Bluetooth range with the battery and the magnet behind the board
- Heat while the battery charges in the closed case

On the computer, the closed case has no collisions, wires included, and every part has a clear way in. The smallest gaps are 0.2 mm between glass and cover, 0.3 mm at the buttons and 0.44 mm between circuit board and shell.

## Licence

The case (everything in this folder) is licensed under [Creative Commons Attribution 4.0 International](LICENSE) (CC BY 4.0). You may use, change, print and sell it if you give credit, for example:

> "WLAN Commander dual console case for the Waveshare 3.5 inch S3 board" by WLAN Geeks, <https://github.com/WiFivomFranMan/wlan-commander-esp32>, CC BY 4.0

The firmware in this repository has its own licences, see the [front page](../../README.md#licences-and-complete-corresponding-source).
