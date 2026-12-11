# Changes

## Unreleased source update (December 2026)

Source changes after the 2.0.0-rc.1 image. A matching USB image has not been
published yet; the rc.1 image does not contain these changes.

### DoveDeX
- New Settings tab with Video, Sound, Samsung DeX desktop and Phone screen
  groups, and a Tools tab for Wi-Fi setup and phone desktop preparation.
- Samsung phones on Android 16 (One UI 8) get the full Samsung DeX desktop over
  Wi-Fi through an overlay display, which is removed again when the session ends.
- Optional "Turn phone screen off during DeX" (Ctrl+Alt+O / Ctrl+Alt+Shift+O).
- Native USB audio and USB session handling for supported Samsung phones.
- Fixed: `backend.sh` in rc.1 source had broken provider values and a wrong
  watcher file name, so the Samsung USB desktop path could not start.

### New, experimental source
- `doveos_v2/dex-legacy/`: receiver for Samsung "DeX for PC" over USB and
  Wireless DeX, with dock keyboard/touchpad input.
- `doveos_v2/dovedex-direct/`: prototype Wi-Fi Direct (WFD) receiver. Not an
  installed app; see its README for scope and limits.

### Power and battery
- Battery saver: the CPU clock is capped on every core while the screen is off.
- Low-battery warnings at 10 % and 5 %; at 3 % the USB stick is safely released.
- Restart and Safe unmount no longer fail while Bluetooth audio is active.

### Desktop and SDK
- Touchpad: physical click plus second-finger drag.
- SDK: picture EXIF orientation, overridable data folder (`DOVEOS_DATA_DIR`),
  build scripts default to `$HOME`, version read from `doveos.h`.
- Runtime licence texts added under `LICENSES/runtime/`.
