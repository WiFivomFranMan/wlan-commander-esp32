# ES3C28P touchscreen UI: decisions

Decided with the board owner. The full wireframe and feature ideas document is separate and not yet committed.

## Decisions

- **No unlock code by default.** Tapping the screen wakes it and shows the status and operator screens. A PIN is an optional setting, off by default. Because of this, anything the screen can change must be low risk (see below).
- **No stealth mode.** The screen follows normal dim and sleep timing. The existing `stealth_led` setting still controls the status LED only.
- **No microSD use.** The firmware does not read or write the SD card. Nothing is stored there.

## What the screen can do without a code

- View status, port state and activity, connection info, battery level, and the log tail.
- Identify (blink the LED), send a serial break, and change the live baud rate of a port.
- Confirm or roll back a pending configuration change.

## What the screen never does, with or without a PIN

- Change the security tier, authorized keys, passwords, Wi-Fi, EAP or mesh credentials.
- Wipe the device. The 10 second BOOT hold remains the only wipe.
- Show private keys, password hashes, or Wi-Fi and mesh secrets.
- Clear the log. This stays an SSH or Bluetooth admin action.

## Open points

- Without a code, anyone holding the device can send a break or change a baud rate on a connected switch console. Decide whether send break needs a hold-to-confirm gesture (suggested: yes).
- The log tail can contain whatever the switch printed, including pasted secrets. Decide whether the log screen is hidden until the optional PIN is set (suggested: yes).
- Optional PIN storage and lockout rules apply only if the PIN setting is turned on.
