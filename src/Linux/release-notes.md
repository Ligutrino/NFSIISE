Native 64-bit Linux build (x86-64) of the C++ translation, OpenGL 2. No 32-bit libraries (multilib) are needed.

- `nfs2se-2.0.0-linux-x86_64.tar.gz`: the game binary with the wrapper files (`nfs2se.conf.template`, `install.win`, `text.*`, `convert_to_lowercase`, `nfs2se.desktop`, `nfs2se.png`).
- Built on Ubuntu 22.04: runs on glibc 2.35 and newer (Ubuntu 22.04+, Linux Mint 21+, Debian 12+, Fedora 36+, ...).
- Needs SDL2 and OpenGL from the system, e.g. `sudo apt install libsdl2-2.0-0 libgl1`.

## Changes since upstream 1.4.x ([zaps166/NFSIISE](https://github.com/zaps166/NFSIISE) `master`)

- **Native 64-bit build** (`./compile_nfs cpp64`): the game memory lives in a guest arena below 2 GiB, chosen at run time, and code addresses are mapped to 32-bit function IDs. The C++ game code was regenerated with 64-bit host support ([Ligutrino/NFSIISE-CPP](https://github.com/Ligutrino/NFSIISE-CPP), branch `android`).
- **Cockpit view** (`CockpitView=1`): in-car camera with the original dashboard (`gamedata/dashhud/pc/dshNN.qfs`), animated steering wheel, speedometer and tachometer needles, and the rear-view mirror drawn inside the dashboard mirror frame. Select it with the "camera view" control. The HUD panels are hidden while the dashboard is shown and the dashboard is hidden in the pause menu. Not available for bonus cars and split screen.
- **Joystick diagnostics**: the joysticks found by SDL are printed at start, `JoystickDebug=1` in `nfs2se.conf` (or `NFS_JOY_DEBUG=1` in the environment) prints raw axes, hat, buttons and the active axis bindings once per second.
- **Joystick fixes**: buttons for right, left, down, up in the documented order, half axes for triggers.
- `nfs2se.conf.template` documents every option (Linux and Android).
- Android port 2.0.0 (touch controls, 64-bit APKs, system buttons) is in the same code base, see the Android release.

## Install

```sh
tar xzf nfs2se-2.0.0-linux-x86_64.tar.gz
cd nfs2se-2.0.0-linux-x86_64
# Copy the "fedata" and "gamedata" directories from the Need For Speed II SE CD-ROM here, then:
./convert_to_lowercase fedata gamedata
./nfs2se
```

The settings are in `~/.nfs2se/nfs2se.conf` (created from `nfs2se.conf.template` at the first run). An existing file from an older version does not have the new options; add them by hand, e.g. to enable the cockpit view:

```sh
echo "CockpitView=1" >> ~/.nfs2se/nfs2se.conf
```

Gamepad example (Xbox layout on Linux: Start as Escape, Back / Select as car reset, dead zone, triggers as half axes):

```
JoystickApplyDeadzone=1
JoystickDisableAxesInMenu=1
Joystick0Axes2=0,1,2,3,4,5:0,0,1,0,0,1
Joystick0EscButton=7
Joystick0ResetButton=6
```
