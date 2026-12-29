# LCDwiki / Hosyond ES3C28P

**State:** community, by [slientnight](https://github.com/slientnight). We do not own this board.

A 2.8 inch touch screen board with two serial ports. Pins, wiring and open questions: [docs/es3c28p-hardware.md](../../docs/es3c28p-hardware.md). How the screen works: [docs/es3c28p-ui-decisions.md](../../docs/es3c28p-ui-decisions.md).

```sh
./firmware/wlc_admin_console/build.sh es3c28p
```

This needs `lvgl@9.5.0` and `LovyanGFX@1.2.36` in addition to the libraries of the [S3 console](../../firmware/wlc_admin_console/README.md#build).

**Tested:** The author reports on a real board: the USB network with Windows 11. The rest of the author's tests are not listed here.

**Changed since:** the display, touch, sound and battery code was moved behind the common board interface, and a live view of the serial ports was added. In this form the firmware was only compiled for this board, not tried on it.
