# Bench test plan, draft 5B

Goal: find out on real parts whether the battery, PoE and USB protection works. Test boards are being prepared now, so stages 1 to 5 may run beside them. **No real battery goes into any board or rig before stage 5.**

The electrical limits below come from the circuit calculation or a datasheet. The temperature, time and repeat limits are sensible choices, for the reviewer to confirm. Nothing has been tested yet. Parts are in [TEST-PARTS.md](TEST-PARTS.md).

## The order, and where to stop

| Stage | What | Needs | May start when |
|---|---|---|---|
| 1 | Measure the real battery and the Waveshare board | things you own or can buy ready-made | now |
| 2 | USB consoles and one console cable, on ready-made modules | modules | now |
| 3 | PoE into one console jack, on hand-wired parts | bench supply up to 60 V | now |
| 4 | Battery circuit with a **fake battery** | test boards, small-part soldering | stage 1 passed |
| 5 | Battery circuit with a **real battery** | stage 4 rig | stage 4 all passed **and** a qualified person has reviewed the battery circuit |
| 6 | Full HAT board | test boards, which do not exist yet | stages 3 and 4 passed for work without a battery; stage 5 and the review as well for 6.11 |
| 7 | Case | a printed case; no print files yet | when print files exist; 7.4, 7.5, 7.9 and 7.10 need stage 6 |

If a test fails, stop that stage, write down what happened and change the design. Do not raise the limit to make it pass.

## Safety rules

1. Nobody works alone in stages 3 to 6. Wear eye protection.
2. No real battery before stage 5. Tests marked **FAKE ONLY** are never done with a real battery.
3. Work with a real battery on a non-burning surface, such as a steel tray on tile, away from anything that burns and with a clear way out. Keep a bucket of water or sand beside it. If a cell smokes or hisses, leave the room and call the fire service. Do not carry it.
4. Stop at once and disconnect if the cell passes 45 C, goes above 4.25 V, swells, smells or hisses. Do not use that cell again.
5. Never leave a charging test alone. Never charge below 0 C.
6. 57 V can hurt, especially with wet hands or a cut. Switch the supply off and wait until it reads under 5 V before touching the wiring.
7. **The battery minus is not ground in this circuit.** The protection sits between them. The ground clip of a mains oscilloscope, or a USB cable to a mains-powered PC, can join the two and bypass the protection. Clip the oscilloscope only to the unit's ground (GND). To see the battery side, use two probes and subtract. Use a supply with floating outputs.
8. Use a 5 V bench supply limited to 1.5 A as the "USB-C" source in stage 4, not a PC.

## Tools

- Three bench supplies with floating outputs and adjustable current limit: 0 to 6 V at 5 A (fake battery), 0 to 12 V at 2 A (USB-C and VBAT), 0 to 60 V at 1 A (PoE)
- Two multimeters, one able to measure 3 A
- Oscilloscope, two channels or more
- Thermometer with a thin wire probe; thermal camera if you can borrow one
- Variable resistor box, 1 to 100 kilohm, in 10 ohm steps or finer
- Electronic load, or power resistors of 10, 3.9, 2.4 and 1.2 ohm (10 W)
- Calipers, 0.01 mm
- Hot-air soldering tools and a magnifier (stage 4 only)

### The fake battery (stage 4)
A bench supply cannot absorb charging current, so it needs help:

- 0 to 6 V supply, set to the battery voltage you want
- 8.2 ohm, 10 W resistor across its output. It absorbs up to 0.45 A at 3.7 V
- 1000 uF, 10 V capacitor across the output, right way round
- 0.15 ohm, 2 W resistor in the plus wire, which acts like the inside of a real cell
- A current meter **after** all of these. It shows what the battery would really give or take

For "backwards", swap the two wires where they enter the test circuit. Never swap them at the capacitor.

---

## Stage 1: measure the real parts

| No. | Do this | Pass | Result |
|---|---|---|---|
| 1.1 | Measure three BL-5C cells from two brands: length, width, thickness in the middle | 53 x 34 mm within 0.5 mm; no thicker than 5.7 mm | |
| 1.2 | Measure the contact positions: distance from each edge, spacing, pad size | write down; the contact block is chosen from this (the model assumes about 3.3 mm spacing) | |
| 1.3 | With a voltmeter, find plus and minus. Note the order seen from the contact edge | same order on all three cells | |
| 1.4 | Check the label or seller's page for a protection board | yes. Do not use cells without one | |
| 1.5 | Put the cell backwards, upside down and both into a cardboard copy of the bay | write down which wrong positions touch the contacts | |
| 1.6 | Waveshare board alone, **USB unplugged**, fed through its battery plug from a supply at 3.7 V. Check plus and minus on the plug with a meter first. Put 0.05 ohm in the minus wire and watch the current on the oscilloscope: start-up, full brightness, Wi-Fi and Bluetooth busy, SD card writing | see the table below | |
| 1.7 | The same at 3.4 V | see the table below | |
| 1.8 | Lower the supply slowly until the board stops | note the voltage. Then add 0.3 V for the two valves | |
| 1.9 | Find out from Waveshare or the AXP2101 datasheet whether the battery input survives 5.1 V for hours. **Do not try it on the board** | a written yes. Datasheet: 4.4 V recommended; the limit that seems to apply is 7 V | |

Reading 1.6 and 1.7. The overload switch may act from 1.19 A, and the USB ports can take 0.51 A of that:

| Highest peak longer than 1 ms | Meaning |
|---|---|
| up to 0.65 A | fine, also with USB consoles on battery |
| 0.65 to 1.1 A | the unit could shut off when USB consoles are in use. Firmware must dim or slow down, or the limit must be redesigned |
| above 1.1 A | the design must change before stage 4 |

## Stage 2: consoles on ready-made modules

Wire the MAX3421E module to the free header pins: clock IO40, data out IO41, data in IO42, select IO39, interrupt IO38. This needs a small test program, which is not written yet.

| No. | Do this | Pass | Result |
|---|---|---|---|
| 2.1 | One USB console cable straight into the MAX3421E module | text both ways at 9600 and 115200 | |
| 2.2 | Repeat with each cable type: FTDI, CP210x, CH340, PL2303, and a switch with its own USB console port | note which work. Each needs its own driver in the program | |
| 2.3 | Add a powered USB hub and four cables at once. Send text on all four for one hour | no lost characters at 9600; note the highest speed that holds | |
| 2.4 | Pull and plug cables during 2.3, 20 times | the other three keep working | |
| 2.5 | Measure the current of each cable at 5 V | at most 0.20 A each, and 0.20 A for all four together when on battery | |
| 2.6 | One MAX3232 module and a Cisco console cable to a real switch | login prompt appears, typing works | |
| 2.7 | Swap the two data wires and repeat on a server's serial port | login prompt appears. This proves what the Network/Server setting has to do | |

**2.3 decides whether four USB consoles at once is possible at all.** It is the largest unknown outside the battery.

## Stage 3: PoE into a console jack

Build the parts of one jack on a board with holes: RJ45 breakout, three fuses (F), three blockers (Z), two 10 V clamps (D), two 3.3 kilohm resistors. Leave the serial chip off at first. The Waveshare board stays out of this stage.

Connections: pin 3 and pin 6 each go fuse, blocker, then to their own clamp. Pins 4 and 5 go fuse, blocker, ground. One 3.3k resistor joins pins 1 and 8, the other joins pins 2 and 7.

Run each row at 12, 18, 24, 48 and 57 V. Start with the supply limited to 0.1 A, then repeat at 0.6 A. Hold for 10 minutes, or until the temperature settles. Then swap plus and minus and repeat.

| No. | Supply across | Expected | Pass | Result |
|---|---|---|---|---|
| 3.1 | pins 1, 2 against 3, 6 | no path | under 1 mA | |
| 3.2 | pins 4, 5 against 7, 8 (common 12 and 24 V injectors) | no path | under 1 mA | |
| 3.3 | pins 1, 2, 3, 6 against 4, 5, 7, 8 | resistors warm, fuses act | see limits below | |
| 3.4 | pins 1, 2, 4, 5 against 3, 6, 7, 8 | the same | see limits below | |
| 3.5 | all eight pins against ground | fuses act | see limits below | |
| 3.6 | pins 4, 5 against ground | fuse acts | see limits below | |

Limits for 3.3 to 3.6:

- The chip side of pins 3 and 6 never passes **13.2 V** either way, measured on the oscilloscope from the moment of plugging in. That is the limit of the serial chip's output.
- Each 3.3k resistor carries V x V / 3300: 0.04, 0.10, 0.17, 0.70 and 0.98 W. Its surface stays below 120 C in free air.
- No fuse, blocker or clamp passes 110 C. Nothing smokes or changes colour.
- **12 and 18 V are the hardest cases**, because the current can be too low to trip the fuse. Up to 1.8 W can stay in a clamp. Hold these for one hour.

| No. | Do this | Pass | Result |
|---|---|---|---|
| 3.7 | Repeat 3.3 and 3.5 at 12 and 57 V with the jack parts heated to 50 C | same limits. The fuse holds less current when hot, so it should trip earlier | |
| 3.8 | Add one serial chip and its capacitors. Repeat 3.3 to 3.6 at all voltages | the chip still talks afterwards at 115200 | |
| 3.9 | Plug 57 V in and out 50 times with the chip fitted | still talks; resistors within 5% of 3.3k | |
| 3.10 | Wait 10 minutes with the supply off, then use the port normally | works by itself, nothing to reset or replace | |
| 3.11 | Last: a real 802.3af/at switch port, then a real 24 V and a real 48 V passive injector | same limits | |

## Stage 4: battery circuit with the fake battery

Build it from the test boards and adapters in the parts list, with short thick wires between battery, protection and load. Parts on adapters are not the final board, so stage 6 repeats these tests. Use a load on the VBAT output instead of the Waveshare board.

Start every session with 4.1. "On" means the load gets power.

### Normal use
| No. | Do this | Pass | Result |
|---|---|---|---|
| 4.1 | Before power: resistance from battery plus to minus, and VBAT to ground | no short | |
| 4.2 | 3.7 V, no USB, lock the door switch | on. VBAT 3.4 to 3.6 V at 0.3 A | |
| 4.3 | Load 0.9 A | stays on for 10 minutes; VBAT 3.0 V or more | |
| 4.4 | USB in, at 3.0, 3.7 and 4.0 V | 0.187 to 0.213 A **into** the battery | |
| 4.5 | USB in, raise the fake battery slowly from 4.0 V | current fades away at 4.16 to 4.24 V and never restarts above that | |
| 4.6 | Pull USB while charging, 0.3 A load | stays on, no dropout on the oscilloscope | |
| 4.7 | Feed VBAT from a second supply at 4.2 V, 1 A (this plays the Waveshare charger) with USB off | no current into the battery, under 0.1 mA | |

### Flat battery
| No. | Do this | Pass | Result |
|---|---|---|---|
| 4.8 | Lower from 3.7 V with a 0.1 A load | cuts off at 2.75 to 2.85 V | |
| 4.9 | Start at 2.3 V, door locked, USB in, then raise slowly | no current at all until 2.6 to 2.8 V | |
| 4.10 | After 4.8, open the door, set 3.7 V, lock the door, **no USB** | on by itself | |

### User mistakes
| No. | Do this | Pass | Result |
|---|---|---|---|
| 4.11 | Battery wires swapped at 4.2 V: no USB, then USB in | under 0.2 mA (sensing resistors only) and nothing gets warm | |
| 4.12 | The same, swapped and back 50 times with USB in | the same, then 4.2 and 4.4 still pass | |
| 4.13 | No battery, USB in, door locked, then open | contacts under 0.05 V. Short them with a wire: no spark, nothing happens | |
| 4.14 | Open the door at 0.9 A load | off at once | |
| 4.15 | Flick the door switch quickly 50 times with USB in | no wrong state, then 4.2 and 4.4 still pass | |
| 4.16 | Touch the wires loosely and wiggle them, like a battery sliding in | same as 4.15 | |
| 4.16b | Pull the battery wire while charging, then open the door. Then put the battery in backwards and lock the door | contacts under 0.05 V once the door is open; then under 0.2 mA | |
| 4.17 | Put 7, 9 and 12 V on the USB input, Waveshare board **not** connected | the part after U23 stays below 6 V; no charging | |

### Overload
| No. | Do this | Pass | Result |
|---|---|---|---|
| 4.18 | Raise the load slowly | off between 1.16 and 1.39 A, and stays off. If it cuts and retries by itself, the cell protector acted first: note it as a fail | |
| 4.19 | Remove the load, wait one minute | still off | |
| 4.20 | Plug USB in and pull it | on again | |
| 4.21 | Trip it again, then open and lock the door | on again | |
| 4.22 | Short VBAT to ground (supply limited to 5 A) | off and stays off. F1 not blown | |
| 4.23 | Wire across U29 (broken overload switch), raise the load | the cell protector cuts at 1.16 to 2.00 A | |
| 4.24 | Short, repeated 20 times with a minute between | 4.18 still passes | |

### Temperature
Replace each sensor with the resistor box. 10 kilohm means 25 C.

| No. | Do this | Pass | Result |
|---|---|---|---|
| 4.25 | Sensor 1: raise from 10k | charging stops at 24 to 26k (about 2 to 4 C) | |
| 4.26 | Sensor 1: lower from 10k | stops at 5.0 to 5.3k (about 43 to 45 C) | |
| 4.27 | Sensor 2: lower from 10k | stops at about 3k (60 C); accept 2.7 to 3.4k | |
| 4.28 | Each sensor: wire broken, then shorted | charging stops, all four times | |
| 4.29 | Real sensors in a plastic bag in warm water at 50 C, battery feeding 0.3 A | no charging, but the unit still runs | |
| 4.30 | Warm the breaker TC1 alone at 0.5 A | opens at 72 to 82 C. Measure the current that still flows | |
| 4.31 | TC1 at 50 C carrying 1.4 A for 30 minutes | does not open | |

**Known weakness at 4.30:** this breaker type does not cut off fully. Its datasheet allows up to 0.2 A to pass once tripped. If the measured value is not acceptable, a one-time thermal fuse is needed as well.

### One broken part at a time: FAKE ONLY
| No. | Do this | Pass | Result |
|---|---|---|---|
| 4.32 | Charger shorted from input to output, 3.7 V | never above 0.37 A into the battery | |
| 4.33 | The same, raise to 4.3 V | the protector stops it at 4.20 to 4.30 V, after about 1 second | |
| 4.34 | The same with sensor 1 at 4.1k (50 C), then 30k (-1 C) | no charging | |
| 4.35 | One valve shorted, repeat 4.7. Then the other | no current into the battery | |
| 4.36 | **Both** valves shorted, then repeat 4.7 with the second supply limited to 1.5 A | the protector stops it between 0.48 and 1.13 A | |
| 4.37 | Q5 shorted, battery backwards | under 0.2 mA | |
| 4.38 | Q1 shorted, battery backwards, USB in | a short spike of a few amps, then 40 mA or less; nothing above 60 C | |
| 4.39 | Door switch held closed, battery backwards | under 0.2 mA | |
| 4.40 | U28 bridged, 3.7 V, USB in | still 0.187 to 0.213 A | |
| 4.41 | U22 forced to "charge allowed", sensor 2 at 2.5k (65 C) | no charging | |

Stage 4 passes only when **every** row passes on the same rig, without replacing a part.

## Stage 5: real battery

Only after stage 4 and the review. Use new BL-5C cells with a protection board. Tape the temperature probe to the cell. Record voltage, current and temperature every minute.

| No. | Do this | Pass | Result |
|---|---|---|---|
| 5.1 | Full charge from about 3.5 V | 0.187 to 0.213 A, ends at 4.16 to 4.24 V, in less than 7 hours; cell less than 5 C above the room | |
| 5.2 | Leave USB in for 2 hours after full, while watching | no current into the cell | |
| 5.3 | Discharge at 0.3 A to cutoff | cutoff at 2.75 to 2.85 V, or earlier by the cell's own protection; note the run time | |
| 5.4 | Discharge at 0.9 A for 10 minutes | cell below 45 C | |
| 5.5 | Put it in backwards for 10 seconds, then the right way | under 0.2 mA backwards, then normal | |
| 5.6 | Swap between two cells with USB in, 20 times | no dropout of the unit, no spark | |
| 5.7 | The Waveshare board as the load, running from the battery | runs, no overload trip in one hour of busy use | |
| 5.8 | The same with USB in, its own charger set to 1 A by firmware | the cell still gets only 0.187 to 0.213 A | |
| 5.9 | Three full charge and discharge rounds | no swelling: thickness within 0.1 mm of 1.1 | |

Never on a real battery: overcharge, a direct short, or the broken-part tests 4.32 to 4.41.

## Stage 6: full HAT board

| No. | Do this | Pass | Result |
|---|---|---|---|
| 6.1 | Look for shorts; power 3.3 V from a supply limited to 0.1 A | no short, no hot chip | |
| 6.2 | Repeat stage 4 on the real board | the same limits | |
| 6.3 | Repeat stage 3 on all four jacks, first without the Waveshare board | the same limits | |
| 6.4 | Each RJ45 port, Network and Server, 9600 and 115200 | works; the other ports are not disturbed | |
| 6.5 | Plug two Network devices together by mistake; choose the wrong setting | no damage, works once corrected | |
| 6.6 | Short each USB port's 5 V to ground, one at a time and then all four | 0.25 A or so each; other ports and screen keep running | |
| 6.7 | Put 12 V on a USB port from outside | port may be lost, but nothing else, and nothing above 110 C | |
| 6.8 | All four USB ports busy on battery | 0.21 to 0.28 A together; no overload trip | |
| 6.9 | Restart the firmware and hold it in reset during 6.2 and 6.6 | protection does not change | |
| 6.10 | All eight consoles busy for 24 hours on USB-C, no battery | no lost port, board below 60 C | |
| 6.11 | Repeat stage 5 on the real board | the same limits | |

## Stage 7: case

Use a **dummy battery** in 7.1 to 7.8: a printed or wooden block, 53 x 34 x 5.6 mm, with foil contacts.

| No. | Do this | Pass | Result |
|---|---|---|---|
| 7.1 | Swap the battery 200 times without tools, also with gloves | latch holds and releases each time; no loose part | |
| 7.2 | Put a steel nut, then metal filings, on the magnet. Swap 20 times | no mark through the film on the dummy | |
| 7.3 | The same with a hard bit 0.5, 0.8 and 1.0 mm thick | note when the dummy is dented. Calculated: above 0.6 mm | |
| 7.4 | Press the screen with 10 kg on a 20 mm pad | no crack; post above the battery keeps its gap | |
| 7.5 | Bad PoE at 57 V on one jack, then on all four, two hours each, 25 C room | bay below 45 C with one. With four about +30 C is expected: charging must stop by itself, and the bay stays below 60 C | |
| 7.6 | Drop from 1 m onto concrete, six sides and four corners | door stays shut, battery contacts stay apart, ring holds | |
| 7.7 | Hang it from the magnet ring with 1 kg extra for 24 hours at 50 C | glue holds | |
| 7.8 | Dummy of 6.1 mm, like a swollen cell | door still closes and opens; nothing presses hard | |
| 7.9 | Finally: real cell, normal use for a day | cell below 45 C | |
| 7.10 | Door off, touch everything a finger can reach, with a meter | nothing above 6 V | |

Do not drop, press or overheat a real battery.

## Record for each session

Date, who was there, rig or board number, room temperature, tool used, readings, pass or fail, photo. A failed part goes in a labelled bag and is not used again.
