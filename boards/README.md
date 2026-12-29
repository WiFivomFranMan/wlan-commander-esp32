# Boards

One folder for each board that needs its own wiring, pins or drivers, named `<maker>-<model>`.

| Board | Firmware | State |
|---|---|---|
| Hosyond ESP32-S3 N16R8 with MAX3232 | [S3 console](../firmware/wlc_admin_console/README.md) | Beta, tested by us: [what was tried](../docs/STATUS.md) |
| [Waveshare ESP32-S3-Touch-LCD-3.5](waveshare-s3-touch-lcd-3.5/README.md) | S3 console with touch screen | In development, tested by us as far as listed |
| [LCDwiki ES3C28P](lcdwiki-es3c28p/README.md) | S3 console with touch screen | Community, by slientnight |
| [LCDwiki ES3C35P](lcdwiki-es3c35p/README.md) | S3 console with touch screen | Community, by slientnight |

The C5 boards are described in the [front page](../README.md#which-firmware-do-i-need).

**Tested by us:** we own it and publish firmware for it. **Community:** its author tested it, and you build it yourself.

To add a board, copy [TEMPLATE.md](TEMPLATE.md) to `<maker>-<model>/README.md` and read [Adding a board](../AGENTS.md#adding-a-board).
