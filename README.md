NFSIISE
=======

![Screenshot](https://raw.githubusercontent.com/zaps166/GitHubCommonContents/master/Screenshots/NFSIISE.png)

Cross-platform wrapper for the Need For Speed™ II SE game with 3D acceleration and TCP protocol!

## GIT clone:

Don't forget to update submodules:
```sh
git submodule update --init --recursive
```

## OpenGL

* By default OpenGL 2 is used (except Android - it always uses GLES2).
* To use OpenGL 1, add `gl1` argument to compilation script.
* To use OpenGL|ES 2, add `gles2` argument to compilation script.

## Ligutrino/NFSIISE 2.0.0

This fork (branch `main`) adds to [zaps166/NFSIISE](https://github.com/zaps166/NFSIISE) a native **64-bit** build (x86-64 and arm64), a **cockpit view** with the original dashboards, and an **Android** port with on-screen touch controls. All changes: [CHANGELOG.md](CHANGELOG.md).

Downloads ([release v2.0.0](https://github.com/Ligutrino/NFSIISE/releases/tag/v2.0.0)):

| File | For |
|---|---|
| `nfs2se-2.0.0-linux-x86_64.tar.gz` | Linux x86-64 PCs (glibc 2.35+: Ubuntu 22.04+, Linux Mint 21+, Debian 12+) |
| `nfs2se-2.0.0-universal.apk` | every Android device (both CPUs inside) |
| `nfs2se-2.0.0-arm64-v8a.apk` | 64-bit Android devices, smaller |
| `nfs2se-2.0.0-armeabi-v7a.apk` | 32-bit Android devices (e.g. Chromecast with Google TV), smaller |
| `nfs2se.conf.template` | configuration template, every option documented |

The game data (`fedata` and `gamedata` from the Need For Speed II **SE** CD-ROM) is not included, see "Run" below.

### Cockpit view

Add `CockpitView=1` to `nfs2se.conf` and select the in-car view with the "camera view" control: the original dashboard of each car (`gamedata/dashhud/pc/dshNN.qfs`), the steering wheel, the tachometer and speedometer needles and the rear-view mirror inside the dashboard frame. OpenGL 2 / GLES 2 and the C++ build only, not for bonus cars and split screen.

## Linux x86-64 (native 64-bit)

```sh
sudo apt install libsdl2-2.0-0 libgl1
tar xzf nfs2se-2.0.0-linux-x86_64.tar.gz
cd nfs2se-2.0.0-linux-x86_64
# copy "fedata" and "gamedata" from the CD-ROM here, then:
./convert_to_lowercase fedata gamedata
./nfs2se
```

* The settings are in `~/.nfs2se/nfs2se.conf` (copied from `nfs2se.conf.template` at the first run). A file from an older version does not have the new options; add them by hand, e.g. `echo "CockpitView=1" >> ~/.nfs2se/nfs2se.conf`.
* Gamepad with Xbox layout (Start as Escape, Back as car reset, triggers as half axes): `JoystickApplyDeadzone=1`, `JoystickDisableAxesInMenu=1`, `Joystick0Axes2=0,1,2,3,4,5:0,0,1,0,0,1`, `Joystick0EscButton=7`, `Joystick0ResetButton=6`.
* Build: `./compile_nfs cpp64` (needs `clang`, `lld`, `libsdl2-dev`, `libgl-dev`; no 32-bit libraries). GitHub Actions (`.github/workflows/linux.yml`) builds the tarball on every push and attaches it to a published release.

## Android (32-bit armeabi-v7a and 64-bit arm64-v8a)

This fork builds Android APKs of the C++ translation for 32-bit (`armeabi-v7a`) and 64-bit (`arm64-v8a`) ARM devices: phones, tablets, Android TV / Chromecast with Google TV. Version 2.0.0 adds:

* **64-bit support** (`arm64-v8a`), from the `port-64bit` branch: the game memory lives in a guest arena below 2 GiB.

* **On-screen touch controls**: a half steering wheel (or tilt steering), gas, brake, handbrake, gear up / down, camera, look back, horn and pause. See below.
* **Cockpit view**: in-car camera with the original dashboard, steering wheel, gauges and the mirror inside the dashboard frame (`CockpitView=1`).
* **Gamepads**: a real gamepad always has priority over the touch controls and the accelerometer, a TV remote is no longer taken as a joystick, gamepad triggers can be used as half axes.
* **System buttons**: Back is Escape (pause), the game freezes while the app is in the background and continues when it comes back, quitting the game closes the app.
* **Log file** for troubleshooting: `/sdcard/Android/data/org.zaps166.NFSIISE/files/nfs2se.log` (the previous run is kept as `nfs2se-anterior.log`), also in logcat with the `NFSIISE` tag.
* High-resolution launcher icons and an Android TV banner.

### Install

1. Download an APK from the [release](https://github.com/Ligutrino/NFSIISE/releases/latest) and install it, e.g. `adb install -r nfs2se-2.0.0-universal.apk`:
   `nfs2se-2.0.0-universal.apk` works on every device, `nfs2se-2.0.0-arm64-v8a.apk` (64-bit) and `nfs2se-2.0.0-armeabi-v7a.apk` (32-bit, e.g. Chromecast with Google TV) are smaller.
   The APK is signed with the debug key from `src/Android/app`; uninstall an APK signed with another key first.
2. Create the `/sdcard/NFSIISE` directory and copy into it `gamedata`, `fedata`, `install.win`, `text.*` (see "Run" below) and the configuration file:
   `adb push nfs2se.conf.template /sdcard/NFSIISE/` (it is read when `nfs2se.conf` is missing; rename it to `nfs2se.conf` for your own settings).
3. Start the game (allow the storage access if Android asks for it).

### Touch controls

The controls appear after the first touch of the screen, only when no gamepad is connected, and only in the race and in the pause menu. A key press on a keyboard hides them until the next touch.

The labels follow the game language from `install.win` (English, French, German, Italian, Spanish, Swedish); the English names are used below.

They work as a virtual joystick named "NFSIISE Touch Controls", so the game must use a joystick:

1. In the game controls menu select the joystick for player 1.
2. Assign each control by touching it on the screen (the controls are shown while the game waits for a control). The game also asks for "look back" and "horn".

During the race:

* **Steering**: the half wheel at the bottom left (move the knob with the thumb; hidden with tilt steering), or tilt the device. The `WHEEL` / `TILT` switch at the top left changes between them (only when the device has an accelerometer) and is remembered.
* **GAS** and **BRAKE** at the bottom right, the thumb can slide between them. With the automatic transmission, reverse is: shift down to R while stopped, then accelerate.
* **HAND BRAKE**, **VIEW** (camera, also the cockpit view), **LOOK BACK**, **HORN**, pause at the right.
* **Sequential gear lever** at the left: tap + / - or slide up / down. The knob shows the current gear (R, N, 1, 2...).
* **RESET** above the lever puts the car back on the road (F11).

In the pause menu and the quit questions: the D-pad at the left moves in the menu (left / right change the music and sound volumes and answer yes / no) and **ACCEPT** or a tap anywhere else accepts.

After a race the system keyboard opens for the player name; tap the screen to show it again.

Options (in `nfs2se.conf`): `TouchControls`, `TouchSteering`, `TouchOpacity`, `TouchScale`, `TouchButtons`, `TiltSensitivity`, `TiltDeadzone`, `TiltInvert`. See the comments in `nfs2se.conf.template`.

### Gamepads on Android

* Triggers rest at -32768 on Android, configure them as half axes: `Joystick0Axes2=0,1,2,3,4,5:0,0,0,0,1,1`.
* The D-pad is turned into buttons 11 (up), 12 (down), 13 (left), 14 (right): `Joystick0DPadButtons=14,13,12,11`.
* Start as Escape and Select as car reset, e.g. `Joystick0EscButton=6` and `Joystick0ResetButton=4`.
* `JoystickDebug=1` prints the joystick state to the log once per second.

### Build

* GitHub Actions (`.github/workflows/android.yml`) builds the APKs (`armeabi-v7a`, `arm64-v8a` and universal) on every push and attaches them to the run as an artifact. Publishing a GitHub release also attaches the APKs and the configuration template to it.
* The C++ game code is the `src/Cpp` submodule from [Ligutrino/NFSIISE-CPP](https://github.com/Ligutrino/NFSIISE-CPP) (branch `android`: the code regenerated with 64-bit host support plus the cockpit view).
* Test builds are `<wrapper version>-android.<N>`, where `N` (also the `versionCode`) is in `src/Android/android-version`. A published release builds with `NFS_RELEASE=yes` and is named only `<wrapper version>` (e.g. `2.0.0`).
* Local build: see "Compile for non-x86 CPUs" → "Android" below.

## Compile for x86:

* To compile the game, you must have:
  * GCC or Clang compiler which can generate **32-bit** code for x86 (set by `$CC` environment variable),
  * **32-bit** OpenGL devel and drivers,
  * **32-bit** SDL2 devel.
  * Yasm assembler,
* On **Debian** you should add 32-bit architecture and install 32-bit dependencies (run as `root`):
```sh
dpkg --add-architecture i386
apt-get update
apt-get install libsdl2-dev:i386 gcc-multilib yasm
```
* Edit the `compile_nfs` script, modify what do you want. Compile the game by executing the script - it will automatically generate executable file inside `Need For Speed II SE` directory:
  * `./compile_nfs` - native compilation for Unix-like systems (Linux, macOS up to Mojave, ...),
  * `./compile_nfs win32` - cross compilation for Windows (on Arch Linux install: `mingw-w64-gcc` and `mingw-w64-sdl2` from AUR).

## Notes About Windows Build using WSL:
* One way is to use WSL (Windows Subsystem for Linux) and install `mingw-w64` which cross-compiles to Windows
```sh
sudo apt install mingw-w64
```
also `gcc-multilib` might be needed to be installed using
```sh
sudo apt install gcc-multilib
```

* Don't install SDL using apt-get, instead take it from their [official repo packages page](https://github.com/libsdl-org/SDL/releases/), get the package with **mingw** suffix

* Inside the package folder you should use the one called *`i686-w64-mingw32`*
* Either copy the `include, bin, lib, share` to your system files (not recommended) or you can modify the following lines in the file `compile_nfs`:

  - On line 27 with:
      ```sh
      C_FLAGS="$COMMON_FLAGS -O2 $CPU_FLAGS"
      ```
      add before the last quotation mark `-I/path/to/include/folder` so that it becomes:
      ```sh
      C_FLAGS="$COMMON_FLAGS -O2 $CPU_FLAGS -I/path/to/include/folder"
      ```

  - On line 23 add the same include directory paramter before the quote

  - On line 39 which has:
      ```sh
      i686-w64-mingw32-ld --enable-stdcall-fixup -o "../Need For Speed II SE/nfs2se.exe" *.o --stack=0x7D00,0x7D00 --heap=0x2000,0x1000 -lws2_32 -lwinmm -lmingwex -lmsvcrt -lkernel32 -lopengl32 -lSDL2 -lSDL2main -lSDL2_test -subsystem=$WIN_SUBSYSTEM $STRIP -e _start &&
      ```
      After the `-lSDL2_test` add `-L/path/to/lib/folder/`
  - Now the command `./compile_nfs win32` should work fine
  - If you try to run the exe, windows will say the dll is missing so you should get it from the `same SDL packages link` but this time the package for `win32-x86`
  - Copy the dll you get from decompressing the zip file and put it in the same directory as the game's exe file
  - Now if you follow the other steps (of copying game data and dealing with possible errors explained futher), it should work fine

## Compile for non-x86 CPUs:

### Information:
* This game can run on ARM devices, also on Android. Only **little-endian** CPUs are supported.
* On **64-bit** CPUs (x86-64, arm64) the game memory is kept in a fixed address range below 2 GiB (`0x10000000`-`0x50000000`) and code addresses are mapped to 32-bit function IDs, because the game code uses 32-bit addresses.
* The performance is a bit lower than the original assembly code.
* May be less stable than assembly code due to possible translation bugs.

### Requirements:
* SDL2 (32-bit) and OpenGL (32-bit).
* Clang compiler and lld linker (must generate 32-bit output).

### Compilation:

#### Linux:
* run `./compile_nfs cpp` (32-bit build),
* run `./compile_nfs cpp64` (native 64-bit build).

#### Android:
* install SDK and NDK for chosen SDL2 version,
* set environment variables: `ANDROID_HOME` and `ANDROID_NDK_HOME`,
* download SDL2 source code and unpack it,
* create symlink to unpacked `SDL2-*` directory into `src/Android/app/jni/SDL`,
* run `./compile_nfs android` or `./compile_nfs android install`.

## Run:

* Copy `fedata` and `gamedata` directories from the Need For Speed™ II SE original CD-ROM into `Need For Speed II SE` directory.
* This game **needs** data from Need For Speed 2 **Special Edition**, otherwise you'll see a 'MOVIE FILE NOT FOUND' message!
* You can delete unnecessary files, e.g. `fedata/pc/text/text.*`, because TCP version uses new files in root directory.
* All files and directories copied from CD-ROM **must** have *small letters* on Unix-like systems!!!
  * Please use the `Need For Speed II SE/convert_to_lowercase` script if you have UPPERCASE names.
* If you want to change the language, edit `install.win` file (with text editor which doesn't modify last line or line edings!) and change the first line. Leave `4nn` as is and modify only language name. Possible languages are:
  * english,
  * french,
  * german,
  * italian,
  * spanish,
  * swedish.
* Run the game.
* The game settings files are located in `~/.nfs2se` (`%AppData%\.nfs2se` on Windows). At the first run, the `nfs2se.conf.template` will be copied there. You can modify the file if you want to configure the game. On Windows, you can use `open_config.bat` to open the config file in notepad.
* On Android devices, copy `gamedata`, `fedata`, `install.win`, `text.*`, `nfs2se.conf.template` (or your own `nfs2se.conf`) into `/sdcard/NFSIISE` or `/storage/emulated/0/NFSIISE` (create `NFSIISE` directory first).
* For Batocera Linux devices (an open-source and completely free retro-gaming distribution), tested with version 39:
  * take Windows version (e.g `nfs2se-win32-v1.4.0.zip` under Releases), unpack it,
  * copy original `fedata` and `gamedata` directories into `Need For Speed II SE` directory,
  * in `Need For Speed II SE` directory create new file `autorun.cmd` with content `CMD=nfs2se.exe`,
  * rename directory `Need For Speed II SE` to `Need For Speed II SE.pc`,
  * place directory `Need For Speed II SE.pc` into your Batocera Linux directory `/userdata/roms/windows/`,
  * to update the game list in Batocera using your controller, press `START` and go to `GAME SETTINGS` → `UPDATE GAMELISTS`, the game is listed under `Windows` section and will be successfully emulated via Wine

## What works:

* Game controllers (reconnected game controllers should be the same),
* Force Feedback (tested on Linux),
* TCP and UDP connection,
* Serial port connection,
* Brightness,
* Sound.

## What does not work:

* Modem connection (it will never work again, this feature has been removed from assembly code),

## Function keys in-game

* F1  - toggle rain
* F2  - car detail
* F3  - view distance
* F4  - toggle horizon
* F5  - toggle HUD (player 1)
* F6  - toggle HUD (player 2)
* F7  - toggle mirror
* F8  - toggle music
* F9  - toggle sound effects
* F10 - brightness
* F11 - reset car (player 1)
* F12 - reset car (player 2)

## Additional information:

* Arch Linux package is available in AUR as `nfs2se-git`.
* Compilation on *BSD systems probably needs changes in compilation script (not tested).
* Night driving is unavailable (original 3D-accelerated version doesn't have it), see [NFSIISEN](https://github.com/zaps166/NFSIISEN) repository. The cockpit view is available with `CockpitView=1` (OpenGL2/GLES2).
* OpenGL 1.x only: if the game crashes it might not restore the gamma properly. In this case run: `xgamma -gamma 1.0`.
* There is Docker based build environment available on [GitHub](https://github.com/thomas-mc-work/nfsiise-build-env).
* LICENSE is only for wrapper source code.
