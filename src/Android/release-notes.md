Android APKs for 32-bit (armeabi-v7a) and 64-bit (arm64-v8a) ARM devices: phones, tablets and Android TV / Chromecast with Google TV.

- `nfs2se-2.0.0-universal.apk`: works on every device (both CPUs inside).
- `nfs2se-2.0.0-arm64-v8a.apk`: 64-bit devices only, smaller.
- `nfs2se-2.0.0-armeabi-v7a.apk`: 32-bit devices (e.g. Chromecast with Google TV), smaller.

## New in 2.0.0

- **64-bit support** (arm64-v8a).
- **On-screen touch controls** (shown after the first touch when no gamepad is connected): half steering wheel or tilt steering, gas, brake, handbrake, sequential gear lever that shows the current gear, RESET, camera, look back, horn and pause. In the pause menu and the quit questions: a D-pad and an accept button.
- **Cockpit view** with the original dashboard, steering wheel, gauges and the mirror inside the dashboard (`CockpitView=1`, selected with the camera view control).
- **Gamepads**: a real gamepad has priority over the touch controls and the accelerometer, the TV remote is no longer taken as a joystick, triggers work as half axes.
- **System buttons**: Back is Escape (pause), the game freezes in the background and continues when it comes back, quitting the game closes the app.
- **Log file**: `/sdcard/Android/data/org.zaps166.NFSIISE/files/nfs2se.log` (and logcat tag `NFSIISE`), `JoystickDebug=1` for joystick diagnostics.
- High-resolution launcher icons and an Android TV banner.
- On-screen labels in the game language (from `install.win`).
- The system keyboard opens for the player name after a race.
- Updated `nfs2se.conf.template` with documentation for all Android options.

## Install

1. Install one APK (e.g. `adb install -r nfs2se-2.0.0-universal.apk`). It is signed with the debug key from the repository; uninstall an APK signed with another key first.
2. Copy `gamedata`, `fedata`, `install.win` and `text.*` from the game into `/sdcard/NFSIISE`.
3. Copy `nfs2se.conf.template` into `/sdcard/NFSIISE` (e.g. `adb push nfs2se.conf.template /sdcard/NFSIISE/`). It is read when `nfs2se.conf` is missing; rename it to `nfs2se.conf` to keep your own settings.
4. For the touch controls: in the game controls menu select the joystick for player 1 and assign each control by touching it.

See the README (section "Android 2.0.0") for the details.
