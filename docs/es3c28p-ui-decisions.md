# Touchscreen UI: decisions

Applies to the ES3C28P (2.8") and ES3C35P (3.5") screen builds. Decided with the board owner.

## Decisions

- **One lock for the whole screen** once the board is set up: a PIN of 4 to 8 digits. See Screen lock. (Until December 2026 there was no lock, only a setting for the live view.)
- **No stealth mode** for the screen. The existing `stealth_led` setting still controls the status LED only.
- **No microSD use.** The firmware does not read or write the SD card.
- **No Find me button on the screen.** The person at the screen is already at the device. Remote identify (app, SSH, USB) still blinks the LED and beeps.
- **Touch calibration** runs on first boot, from More > Calibrate touch, or by holding a finger on the screen for 8 seconds.

## Settings the screen can change

Only while the screen is unlocked. All changes go through `ConfigStore::stage_config`, the same commit-confirm path the app and SSH use.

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

## Screen lock

`screen_lock` is `pin` or `none`. Never chosen (`unset` in `info`) means locked, once the board is set up: nobody can unlock it before its owner sets a PIN or chooses `none`. A board that is not set up has no owner and no lock.

- **Locked:** the board's name, the number of ports online, network yes or no, the battery, and Unlock. No addresses, network names, codes, settings, log or serial text. A change made on this screen and waiting for Keep is mentioned.
- **Unlocked:** everything, also the live view (the last 400 lines of a port).
- **Locks** when the screen goes dark, after a restart, with Lock (status bar, or More), with the side button, and when the lock or its PIN changes. With "Screen off after: Never" it locks 10 minutes after the last touch.
- **Two barriers.** One page on the top layer covers all others, and whatever is open is closed when the screen locks. Besides that, every action the screen can ask for refuses while it is locked, so a page somebody adds later cannot change anything by mistake.
- **Wrong PINs:** after five the board waits 30 seconds, then twice as long each time, up to an hour. A restart does not end the wait. The PIN is kept only as a hash.
- **Who sets it:** only a signed-in owner (Bluetooth, SSH: Ctrl-] and then v), or the first setup. `screen_pin` alone also switches the lock on. The SSH way keeps the setting at once, without the 90 seconds, because it cannot cut a connection.
- **Still possible while locked:** stopping "Here I am"; the BOOT button for setup over USB and for the wipe; and, on boards whose touch can be badly calibrated, holding a finger for 8 seconds. That calibration is stored only if the right PIN follows, otherwise it is gone when the screen goes dark.
- **What it does not stop:** somebody who can press BOOT and connect a cable. They can read the log on the board, or add a login key of their own.
- **Older settings:** `live_view_pin` of the first firmware with a PIN becomes the screen's PIN. `live_view` is accepted and changes nothing; `info` still reports it for older apps.
- The text of the live view is forgotten when the port goes away, when the lock changes, and after the screen was dark for ten minutes. Before a PIN is set nothing is kept.

## Not built yet

- Send break (hold-to-confirm), log screen, named port profiles, port alerts.
