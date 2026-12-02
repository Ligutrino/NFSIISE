# Changelog

## 2.0.0

Changes since upstream [zaps166/NFSIISE](https://github.com/zaps166/NFSIISE) `master` (66cbaf4, "Fix view distance for split screen").

### All platforms

- **64-bit support** (x86-64 and arm64): the game memory lives in a guest arena below 2 GiB, chosen at run time, and code addresses are mapped to 32-bit function IDs. The C++ game code (`src/Cpp`) was regenerated with 64-bit host support and now comes from [Ligutrino/NFSIISE-CPP](https://github.com/Ligutrino/NFSIISE-CPP), branch `android`.
- **Cockpit view** (`CockpitView=1`, OpenGL2 / GLES2, C++ build): in-car camera with the original dashboard (`gamedata/dashhud/pc/dshNN.qfs`), animated steering wheel, speedometer and tachometer needles, and the rear-view mirror drawn inside the dashboard mirror frame. Selected with the "camera view" control. The HUD panels are hidden while the dashboard is shown, and the dashboard is hidden in the pause menu. Not available for bonus cars and split screen.
- **Joystick diagnostics**: the joysticks found by SDL are printed at start; `JoystickDebug=1` (or `NFS_JOY_DEBUG=1`) prints raw axes, hat, buttons and the active axis bindings once per second.
- `nfs2se.conf.template` documents every option, including the new ones.

### Linux x86-64

- Native 64-bit build: `./compile_nfs cpp64`, no 32-bit (multilib) libraries needed.
- Release tarball `nfs2se-2.0.0-linux-x86_64.tar.gz`, built by GitHub Actions (`.github/workflows/linux.yml`) on Ubuntu 22.04 (glibc 2.35 and newer).

### Android (armeabi-v7a and arm64-v8a)

- One APK per CPU plus a universal APK (`nfs2se-2.0.0-{armeabi-v7a,arm64-v8a,universal}.apk`), built by GitHub Actions (`.github/workflows/android.yml`). APK version `2.0.0-android.N`.
- **On-screen touch controls**: half steering wheel or tilt steering, gas, brake, handbrake, gear up / down, camera, look back, horn and pause; arrows, wheel as left / right and accept in the pause menu. Labels in the game language from `install.win`.
- **Gamepads**: a real gamepad has priority over the touch controls and the accelerometer, the TV remote is no longer opened as a joystick, triggers can be half axes, D-pad as buttons 11-14.
- **System buttons**: Back is Escape (pause), the game freezes in the background and continues when it comes back, quitting the game closes the app.
- **Log file** `/sdcard/Android/data/org.zaps166.NFSIISE/files/nfs2se.log` (previous run: `nfs2se-anterior.log`) and logcat tag `NFSIISE`.
- High-resolution launcher icons and an Android TV banner.
