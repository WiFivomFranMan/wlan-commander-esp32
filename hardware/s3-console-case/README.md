# Case for the S3 console

A snap-together case for the ESP32-S3 running the [S3 console](../../firmware/wlc_admin_console/) firmware and a MAX3232 module: USB-C at one end, DB9 at the other. Magnets hold it to a rack.

**Not printed yet.** This is the December 24, 2026 design (R12), checked on the computer model only. Print the test base and test lid first.

Print settings, magnet sizes, assembly and pictures: <https://wlancommander.com/sensors/esp32-s3/enclosure/>

## Files

| File | What it is |
|---|---|
| [`console-case.scad`](console-case.scad) | The OpenSCAD source of all parts. Choose one with `part` |
| [`stl/console-case-base.stl`](stl/console-case-base.stl) | Base |
| [`stl/console-case-lid.stl`](stl/console-case-lid.stl) | Lid, one colour, no lettering |
| [`stl/console-case-magnet-locks.stl`](stl/console-case-magnet-locks.stl) | Two loose bars that hold the floor magnets |
| [`stl/console-case-release-fork.stl`](stl/console-case-release-fork.stl) | Tool that opens the lid |
| [`stl/console-case-lid-two-colour.stl`](stl/console-case-lid-two-colour.stl), [`stl/console-case-lid-labels.stl`](stl/console-case-lid-labels.stl) | Lid with flush labels, two parts in two colours |
| [`stl/console-case-test-base.stl`](stl/console-case-test-base.stl), [`stl/console-case-test-lid.stl`](stl/console-case-test-lid.stl) | The DB9 end only, for a fit test |

The STL files are the same as on the website. To make one again:

```sh
openscad --export-format binstl -D 'part="base"' -o console-case-base.stl console-case.scad
```

`part` is `base`, `lid`, `locks`, `fork`, `lid_body` (lid for two colours), `lid_text` (labels), `test_base` or `test_lid`. The labels use the Liberation Sans font.

It fits a Hosyond ESP32-S3 N16R8 and a YL-97 MAX3232 module, a board of about 31 × 26 mm.

## Licence

The case (everything in this folder) is licensed under [Creative Commons Attribution 4.0 International](LICENSE) (CC BY 4.0). You may use, change, print and sell it if you give credit, for example:

> "WLAN Commander serial console case" by WLAN Geeks, <https://wlancommander.com/sensors/esp32-s3/enclosure/>, CC BY 4.0

The firmware in this repository has its own licences, see the [front page](../../README.md#licences-and-complete-corresponding-source).
