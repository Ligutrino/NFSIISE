Android APK for 32-bit ARM devices (armeabi-v7a): phones, tablets and Android TV / Chromecast with Google TV.

## New in 2.0.0

- **On-screen touch controls** (shown after the first touch when no gamepad is connected): half steering wheel or tilt steering, gas, brake, handbrake, gear up / down, camera, look back, horn and pause. In the pause menu: arrows, the wheel as left / right and an accept button.
- **Cockpit view** with the original dashboard, steering wheel, gauges and the mirror inside the dashboard (`CockpitView=1`, selected with the camera view control).
- **Gamepads**: a real gamepad has priority over the touch controls and the accelerometer, the TV remote is no longer taken as a joystick, triggers work as half axes.
- **System buttons**: Back is Escape (pause), the game freezes in the background and continues when it comes back, quitting the game closes the app.
- **Log file**: `/sdcard/Android/data/org.zaps166.NFSIISE/files/nfs2se.log` (and logcat tag `NFSIISE`), `JoystickDebug=1` for joystick diagnostics.
- High-resolution launcher icons and an Android TV banner.
- Updated `nfs2se.conf.template` with documentation for all Android options.

## Install

1. Install `nfs2se-2.0.0-armeabi-v7a.apk` (e.g. `adb install -r nfs2se-2.0.0-armeabi-v7a.apk`). It is signed with the debug key from the repository; uninstall an APK signed with another key first.
2. Copy `gamedata`, `fedata`, `install.win` and `text.*` from the game into `/sdcard/NFSIISE`.
3. Copy `nfs2se.conf.template` as `/sdcard/NFSIISE/nfs2se.conf` (e.g. `adb push nfs2se.conf.template /sdcard/NFSIISE/nfs2se.conf`).
4. For the touch controls: in the game controls menu select the joystick for player 1 and assign each control by touching it.

See the README (section "Android 2.0.0") for the details.
