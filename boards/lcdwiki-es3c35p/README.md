# LCDwiki / Hosyond ES3C35P

**State:** community, by [slientnight](https://github.com/slientnight). We do not own this board.

A 3.5 inch touch screen board with one serial port. Pins, wiring and open questions: [docs/es3c35p-hardware.md](../../docs/es3c35p-hardware.md). How the screen works: [docs/es3c28p-ui-decisions.md](../../docs/es3c28p-ui-decisions.md).

```sh
./firmware/wlc_admin_console/build.sh es3c35p
```

This needs `lvgl@9.5.0` and `LovyanGFX@1.2.36` in addition to the libraries of the [S3 console](../../firmware/wlc_admin_console/README.md#build).

**Tested:** The author has not tried this board on hardware.

**Changed since:** the display, touch, sound and battery code was moved behind the common board interface, and a live view of the serial ports was added. In this form the firmware was only compiled for this board, not tried on it.
