# LCDwiki / Hosyond ES3C35P

**State:** community, by [slientnight](https://github.com/slientnight). We do not own this board.

A 3.5 inch touch screen board with one serial port. Pins, wiring and open questions: [docs/es3c35p-hardware.md](../../docs/es3c35p-hardware.md). How the screen works: [docs/es3c28p-ui-decisions.md](../../docs/es3c28p-ui-decisions.md).

```sh
./firmware/wlc_admin_console/build.sh es3c35p
```

This needs `lvgl@9.5.0` and `LovyanGFX@1.2.36` in addition to the libraries of the [S3 console](../../firmware/wlc_admin_console/README.md#build).

**Tested:** By its author it was only built, "not tested on hardware" ([issue #2](https://github.com/WiFivomFranMan/wlan-commander-esp32/issues/2)).

**Changed since:** the display, touch, sound and battery code was moved behind the common board interface, and a live view of the serial ports was added. In this form the firmware was only compiled for this board, not tried on it. A board that is set up locks its screen with a PIN; see [the 3.5" Waveshare board](../waveshare-s3-touch-lcd-3.5/README.md) for how it works.
