# Parts for the tests and the case

For the tests in [BENCH-TEST-PLAN.md](BENCH-TEST-PLAN.md). **Nothing has been ordered.** Prices and stock are not listed because they change.

Buy lists 1 to 3 only as you reach each stage. List 4 is the full HAT: **do not buy it yet**. Test results can still change it.

## 1. For stages 1 and 2 (buy first)

| Qty | Part | For | State |
|---|---|---|---|
| 3 | BL-5C battery with protection board, from two brands | 1.1 to 1.5, later stage 5 | use a known brand; some copies have no protection |
| 1 | Charger made for the BL-5C | bringing cells to a known charge | |
| 1 | Resistor 0.05 ohm, 1%, 1 W | 1.6 | |
| 1 | Plug and wires that fit the Waveshare battery socket | 1.6 | check plus and minus with a meter |
| 1 | [Adafruit USB Host FeatherWing, MAX3421E, no. 5858](https://learn.adafruit.com/adafruit-usb-host-featherwing-with-max3421e) | 2.1 to 2.5 | same chip as the HAT. Its page does not mention hubs, so 2.3 is a real question |
| 1 | Powered 4-port USB hub, if possible with the USB2514B chip | 2.3 | chip often not stated by sellers |
| 4 | USB console cables: FTDI, CP210x, CH340, PL2303 | 2.2, 2.3 | use what you own |
| 1 | MAX3232 module | 2.6, 2.7 | the pin order differs between sellers, so check it first |
| 1 | RJ45 socket on a breakout board | 2.6, 2.7 | |

## 2. For stage 3, PoE on one jack

One jack needs 3 fuses, 3 blockers, 2 clamps and 2 resistors. The amounts include spares, because parts may die.

| Qty | Part | State |
|---|---|---|
| 10 | Bel 0ZCJ0005FF2E fuse | [checked](https://media.onlinecomponents.com/productfiles/mf-bef/ds-cp-0zcj-series.pdf): 60 V, holds 0.05 A, trips by 0.15 A |
| 10 | Bourns TBU-CA025-200-WH blocker | [checked](https://www.bourns.com/docs/Product-Datasheets/TBU-CA.pdf): acts at 0.2 to 0.4 A, 250 V |
| 6 | WeEn SMBJ10CA clamp | [checked](https://www.mouser.com/datasheet/2/848/SMBJ_Series-2887164.pdf): 11.2 to 12.2 V. Do not swap for another maker without checking this |
| 6 | 3.3 kilohm, 2 W resistor | any maker |
| 3 | MAX3221E, 5 capacitors of 100 nF each, adapter boards | for 3.8 to 3.10 |
| 2 | RJ45 breakout boards, cables to cut | |
| 1 | Passive PoE injectors 24 V and 48 V, one of each, and a PoE switch port | for 3.11, last |

## 3. For stages 4 and 5, battery circuit

| Qty | Part | State |
|---|---|---|
| 1 | [TI BQ24040EVM](https://www.ti.com/tool/BQ24040EVM) charger board | active. Change its charge resistor to 2.70 kilohm and its first-charge resistor to 2.0 kilohm |
| 1 | TI TPS2553DBV1EVM-364 overload board (the "1" version) | exists, [few in stock when looked up](https://www.digikey.be/en/products/base-product/texas-instruments/296/TPS2553/67068). Set to 20.0 kilohm |
| 1 | TI TPS2553DBVEVM-364, second charge limit | exists, none in stock when looked up. Otherwise the chip on an adapter. Set to 80.6 kilohm |
| 1 | [TI BQ29700EVM-610](https://www.ti.com/tool/BQ29700EVM-610) cell protector board | carries the **BQ29700**, with other limits. Its chip must be swapped for the BQ29737DSER and the 0.050 ohm resistor added, and its switches compared with the CSD83325L |
| 3 | BQ29737DSER | [checked](https://www.digikey.com/en/products/detail/texas-instruments/BQ29737DSER/15857193), 1.5 x 1.5 mm |
| 3 | CSD83325LT | [checked](https://www.ti.com/product/CSD83325L/part-details/CSD83325LT), only needed if the board's own switches are too different |
| 4 | LTC4411ES5#TRMPBF on SOT-23-5 adapters | [checked](https://www.analog.com/media/en/technical-documentation/data-sheets/4411fa.pdf) |
| 3 | TPS3839L30DBZR on SOT-23 adapters | checked |
| 6 each | AO3401A and BSS138 on SOT-23 adapters | |
| 2 each | TLV1702 and BQ24314 on adapters | |
| 2 | TPS2553 chips on SOT-23-6 adapters | spare for the boards above |
| 3 | Semitec 103AT-2 sensor | |
| 3 | Bourns NR77AB0 heat breaker | [opens at 77 C, can pass up to 0.2 A after that](https://www.bourns.com/docs/Product-Datasheets/nr.pdf) |
| 5 | 2 A fuse with holder | |
| 1 | Two-pole changeover switch, any size | stands in for the door switch |
| 1 set | Resistors and capacitors from list 4 | |
| 1 each | 8.2 ohm 10 W, 0.15 ohm 2 W, 1000 uF 10 V | the fake battery |
| 3 | New BL-5C cells with protection | stage 5 only |
| 1 | Steel tray, tile, bucket of sand or water | stages 4 and 5 |

## 4. Full HAT

See [board-parts.csv](board-parts.csv), which has the parts chosen for the test boards.

## 5. Case parts (do not buy or print yet)

| Qty | Part | State |
|---|---|---|
| 10 | Printed parts in flame-retardant PETG: shell, cover, screen rest, battery bay, large shield, small shield, door, latch, ring cover, contact block holder | drawn |
| 1 | Magnet ring, 55.9 mm outside, 47 mm inside, 4 mm or thinner | as sold for phone cases |
| 4 | M2 x 14 plastic screw, head 4 mm | hold case and cover together |
| 3 | Nylon spacer, 4.4 mm wide, 3.55 mm high, with 3 screws about M2 x 8 | hold the screen board |
| 3 | M2 x 4 screw and 1.1 mm thin nut | battery bay |
| 3 | M2 x 5 countersunk nylon screw and nut | shields |
| 1 | Pin 1.5 x 16 mm and a small latch spring | spring **to choose** |
| 1 | Tough polyester film, 0.12 mm | pull ribbon and battery cover |
| 1 | Soft foam, 16 x 26 x 1.5 mm | in the door |
| 1 | Two-part epoxy, thread lock for plastic | |

