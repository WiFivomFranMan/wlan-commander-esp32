# Touchscreen UI: decisions

Applies to the ES3C28P (2.8") and ES3C35P (3.5") screen builds. Decided with the board owner.

## Decisions

- **No unlock code by default.** Tapping the screen wakes it and shows the status and operator screens.
- **No stealth mode** for the screen. The existing `stealth_led` setting still controls the status LED only.
- **No microSD use.** The firmware does not read or write the SD card.
- **No Find me button on the screen.** The person at the screen is already at the device. Remote identify (app, SSH, USB) still blinks the LED and beeps.
- **Touch calibration** runs on first boot, from More > Calibrate touch, or by holding a finger on the screen for 8 seconds.

## Settings the screen can change

All changes go through `ConfigStore::stage_config`, the same commit-confirm path the app and SSH use.

| Setting | Protection | Confirm |
|---|---|---|
| Port baud, data bits, parity, stop bits (apply now) | none | live change, not saved |
| Port defaults (save as default) | none | confirmed at once |
| Status light (`stealth_led`) | none | confirmed at once |
| Bluetooth long range (`ble_long_range`) | none | confirmed at once |
| Brightness, screen-off time, find-me beep volume | none | screen-only setting (NVS `wlc_ui`) |
| USB mode (`usb_role`) | BOOT button press | board restarts, then Keep or Undo on Home within 90 s |
| Connection mode (`deployment_mode`) | BOOT button press | Keep or Undo on Home within 90 s |
| Restart | BOOT button press | none |

- The BOOT press proves someone is holding the device. While the screen is waiting for it, a short BOOT press does not open the 60 s USB provisioning window.
- Connection modes are only offered when their Wi-Fi settings were already saved during setup.
- **Keep** only works for a change made on the screen. A change from the app or SSH shows **Undo** only and must be confirmed from where it was made.

## What the screen never does

- Change the security tier, authorized keys, passwords, Wi-Fi, EAP or mesh credentials.
- Wipe the device. The 10 second BOOT hold remains the only wipe.
- Show private keys, password hashes, or Wi-Fi and mesh secrets.
- Clear the log.

## Live view

A live view of each port exists. It has no PIN: anybody at the screen can read the last 400 lines.

## Not built yet

- Send break (hold-to-confirm), log screen (hidden until an optional PIN is set), optional PIN, named port profiles, port alerts.
