# Eight-port console HAT for the Waveshare 3.5 inch S3 board

> **Design in progress. Nothing here has been built, printed or tested on real parts.** There are no board files to order yet. **Do not build the battery circuit**: it has not been reviewed by a qualified person, and a lithium cell can catch fire if it is wrong.

A board that plugs onto the 2 x 16 header of the Waveshare ESP32-S3-Touch-LCD-3.5, with no loose wires, and a case around both:

- **Four RJ45 consoles.** Each port is switched in software between Network (plain patch cable to a Cisco-style console port) and Server (blue Cisco console cable to a DB9 port).
- **Four USB-A consoles** for USB console cables and for gear with a USB console port. The HAT has its own USB host chip and hub, so the board's USB-C port stays free.
- **Optional flat BL-5C battery**, swapped without tools. With the bay empty the unit runs from USB-C.

The case is 78.8 x 113.4 x 25.5 mm.

![The case from several sides, taken apart, and with the battery door open](images/layout.png)

## Status, January 2, 2027

| Part | State |
|---|---|
| Circuit | drawn; checked by program and against datasheets. Changes made on January 2 have not been simulated again |
| Case | drawn; the chips and switches in it are in rough places, not those of the final board |
| Board | parts chosen; placing and wiring them (six layers) is in progress. **KiCad project, Gerbers and placement file are not here yet** |
| Firmware | **none yet.** The [S3 console firmware](../../firmware/wlc_admin_console/) does not know this HAT |
| Real hardware | none |

## Files

| File | What |
|---|---|
| [`circuit/console-hat-circuit.pdf`](circuit/console-hat-circuit.pdf) | the circuit, 13 pages. Free pins of U1, U7, U12 and U13 may still be swapped while the board is wired |
| [`board-parts.csv`](board-parts.csv) | every part on the board, with maker and LCSC numbers |
| [`step/console-hat-layout.step`](step/console-hat-layout.step) | the whole case and a simple model of both boards, for any CAD program |
| [`source/`](source/) | the text the 3D model was made from, in the Partdown format |
| [`circuit/`](circuit/) | the circuit as data, with its checks |
| [`BENCH-TEST-PLAN.md`](BENCH-TEST-PLAN.md), [`TEST-PARTS.md`](TEST-PARTS.md) | tests, safety rules and parts for them |

The scripts need Python 3; `schem.py` also needs matplotlib and `misuse.py` needs NumPy. Run them in `circuit/`:

| Script | Does |
|---|---|
| `net.py` | the circuit from the design stage |
| `design.py` | the board's real parts and pin numbers, and every change since `net.py`. **Change parts here** |
| `check.py` | checks the wires and both port settings in `net.py` |
| `poe.py` | calculates what PoE on a console jack does to each part, from `net.py` |
| `misuse.py` | simulates the battery circuit in cases of misuse and failed parts |
| `schem.py out.pdf` | draws the circuit from `design.py` |

`check.py`, `poe.py` and `misuse.py` do not see the changes in `design.py`.

## Rule for every change

Assume that users will do every wrong thing: battery backwards, shorted ports, PoE of any kind and voltage on a console jack. The protection must be in the hardware and must still work when the firmware hangs. Swapping the battery must need no tools and leave no loose parts.

## Where help is welcome

Open an issue before you start, so that two people do not do the same work.

1. **Battery review** by someone qualified: pages 3 to 6 of the circuit.
2. **Header check:** compare J1 on page 2 with a real Waveshare board, pin by pin. A mistake here ruins every board.
3. **USB test on ready-made parts:** a MAX3421E board with a USB2514B hub and four console cables (stage 2 of the test plan). Four USB consoles at once are unproven.
4. **Firmware:** MAX3421E USB host with a hub, SC16IS752 for serial ports 3 and 4, TCA9535 for the port settings. NET and SRV of one port must never both be on.
5. **Battery contacts and door switch:** no fitting part is chosen. The switch in the parts list is only for the bench and does not fit the door. Measurements of real BL-5C cells help too.
6. **Open parts:** D13 to D46 should clamp at 11.2 to 12.2 V (WeEn SMBJ10CA); the listed part goes to 12.8 V. U14 to U21 may become the cheaper SP3221E. U3 (BQ29737) and U6 (MAX3421E) are hard to get; never replace U3 with the BQ29700.

## What it may cost

Estimates from January 2, 2027, for boards assembled by JLCPCB, before shipping and import tax. Without the Waveshare board, battery and case.

| Boards | With battery circuit | Without |
|---|---|---|
| 2, in total | about $430 to $470 | about $345 |
| 100, each | about $60 | about $45 |
| 1,000, each | about $48 | about $37 |

The low figures for 2 boards count on the cheaper SP3221E. The assembler's setup, about $175, is charged again with every order.

## Licence

[CC BY 4.0](LICENSE) for everything in this folder. Waveshare's own drawings and 3D files are not included; its board is modelled here with simple shapes.
