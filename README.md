<img src="docs/resources/readme/hero.jpg" alt="KDE Plasma on two phones lying on a table: Arch Linux on a Galaxy A16, and Debian 13 on a Galaxy S10 with Zygone's menu open" width="100%">

<p align="center"><sub>KDE Plasma on a Galaxy A16 with Arch Linux (top) and a Galaxy S10 with Debian 13, both drawn by Zygone. The card on the S10 is Zygone's own menu.</sub></p>

[![Latest release](https://img.shields.io/github/v/release/ravindu644/zygone?label=Release&style=for-the-badge)](https://github.com/ravindu644/zygone/releases/latest)
[![License: GPL v3](https://img.shields.io/badge/License-GPLv3-blue.svg?style=for-the-badge)](./LICENSE)

# Zygone

Zygone turns a rooted Android phone's screen into a Wayland socket. Share it with a
[Droidspaces](https://github.com/ravindu644/Droidspaces-OSS) container, and the container's desktop comes up on
the phone's own screen.

Hold Volume Down to go back to Android. Tap a Quick Settings tile to return to the desktop, just as you left it.

- **Any desktop, unpatched, on the phone's GPU.** Zygone speaks plain Wayland, so the desktop is your choice.
  Booted so far: Plasma, Plasma Mobile, GNOME, Phosh, Hyprland, Niri, Sway, Weston, and XFCE through Xwayland.
  GPU acceleration works on Adreno and Mali.
- **Rotation and scale done for the desktop.** Zygone turns and scales the picture itself, from its menu on
  the screen's edge, so a desktop needs no rotation or odd scale of its own.
- **Android and Linux, one tap apart.** The desktop waits while you use Android, and Zygone's small
  [companion app](docs/INSTALL.md#the-app) brings it back, from its icon or a Quick Settings tile.
- **Touch, mouse, keyboard and sound.** The touchscreen can be a touchpad, a USB mouse or keyboard can be
  plugged in, and sound comes out of the phone, with the volume keys on the desktop's own volume.
- **The phone as a Linux computer.** In a takeover Android stops and the container boots in its place. With
  Droidspaces' host networking it runs the phone's Wi-Fi itself; in NAT mode it has no network. Android
  comes back after it.
- **Not tied to one phone maker.** The picture goes through Android's own display service, so Zygone has no
  display driver code. Tested on Samsung, Xiaomi, OnePlus, Google Pixel and vivo so far.

## Get started

1. Have a rooted phone with Android 10 or newer, and a Droidspaces container on it that boots systemd, with a
   desktop installed. A few parts need Android 11 or 12: see [what you need](docs/INSTALL.md#what-you-need).
2. Install the zip from the [releases page](https://github.com/ravindu644/zygone/releases) as a module in
   KernelSU, Magisk or APatch, and reboot. The module's description then says `🟢 Daemon running`. Test, as root:

   ```
   /data/local/zygone/bin/zygone check   # can this phone do it? changes nothing
   /data/local/zygone/bin/zygone clawd   # shows Clawd, the test program, for 30 seconds
   ```

3. Give the container the screen with a bind mount, and set up its desktop's units, once each, on
   [Desktops](docs/DESKTOPS.md#give-the-container-the-screen). Then start the container, and its desktop
   comes up by itself.
4. For the way back from Android, install the [companion app](docs/INSTALL.md#the-app) from the same releases
   page, allow it root, and add its **Linux** tile to the Quick Settings.

With a root solution other than KernelSU, Magisk or APatch, see [Getting started](docs/INSTALL.md#install).
To give the phone to Linux alone, read [Takeover](docs/TAKEOVER.md).

## Screenshots

<table>
  <tr>
    <td width="25%" align="center" valign="top"><img src="docs/resources/readme/01-plasma-menu.png" width="100%"><br>Plasma, Galaxy A16</td>
    <td width="25%" align="center" valign="top"><img src="docs/resources/readme/02-xfce-s10.png" width="100%"><br>XFCE, Galaxy S10</td>
    <td width="25%" align="center" valign="top"><img src="docs/resources/readme/03-xfce-a16.png" width="100%"><br>XFCE, Galaxy A16</td>
    <td width="25%" align="center" valign="top"><img src="docs/resources/readme/04-gnome-poco.jpg" width="100%"><br>GNOME, POCO F6</td>
  </tr>
</table>

The Plasma shot has Zygone's own menu open. The POCO F6 runs GNOME on Ubuntu 26.04, in a photo by Ss.

> [!WARNING]
> A takeover stops Android: every open app closes, and there are no calls, notifications or mobile data until it
> is back.

## Documentation

| Page | What it covers |
|------|----------------|
| [Getting started](docs/INSTALL.md) | What you need, the install, the daemon at boot, Clawd, the first desktop, and the companion app. |
| [Desktops](docs/DESKTOPS.md) | The bind mount that gives a container the screen, and the systemd units that bring XFCE, Plasma or Plasma Mobile up with it. |
| [GPU](docs/GPU.md) | Drawing with the phone's GPU: Turnip on Adreno, Mali, VirGL. |
| [Touch, mouse and keyboard](docs/INPUT.md) | Zygone's menu and keyboard, touchpad mode, the mouse's speed, and the phone's keys. |
| [Sound](docs/SOUND.md) | The pipe to the phone's speaker, and PulseAudio or PipeWire on it. |
| [Takeover](docs/TAKEOVER.md) | The phone as a Linux computer, without Android, and the way back. |
| [Command line reference](docs/USAGE.md) | Every command and option, the files, and the exit codes. |
| [Troubleshooting](docs/TROUBLESHOOTING.md) | Messages and symptoms, each with its cause and fix. |
| [Devices](docs/DEVICES.md) | What ran on which phone, and what was measured. |
| [Benchmarks](docs/BENCHMARKS.md) | Why a score inside a desktop decides nothing, and what to measure instead. |

For developers: [architecture](docs/ARCHITECTURE.md) (how it works), [roadmap](ROADMAP.md),
[findings](findings.md), [toolchains](TOOLCHAINS.md), the [research](docs/research/README.md) behind the
design, and [AGENTS.md](AGENTS.md) for the build, the tests and the rules.

## Credits

- [Wayland](https://gitlab.freedesktop.org/wayland/wayland), whose libwayland the server is built on, under
  the MIT license.
- [wayland-protocols](https://gitlab.freedesktop.org/wayland/wayland-protocols), the xdg-shell, linux-dmabuf,
  presentation-time, viewporter, fractional-scale, single-pixel-buffer, pointer-constraints and pointer-gestures
  protocols, under the MIT license.
- [libffi](https://github.com/libffi/libffi), which libwayland needs, under the MIT license.
- [virglrenderer](https://gitlab.freedesktop.org/virgl/virglrenderer), which draws a guest's OpenGL on the phone's GPU,
  under the MIT license. Parts of it come from [Mesa](https://gitlab.freedesktop.org/mesa/mesa).
- [libepoxy](https://github.com/anholt/libepoxy), which virglrenderer needs, under the MIT license.
- [libinput](https://gitlab.freedesktop.org/libinput/libinput), whose touchpad gestures are the ones of touchpad mode:
  their states, times and distances were ported from it, under the MIT license.
- [Cantarell](https://gitlab.gnome.org/GNOME/cantarell-fonts), the splash's and the menu's font, under the
  [SIL Open Font License](src/clawd/OFL-Cantarell.txt).
- The Android robot is reproduced or modified from work created and shared by Google and used according to
  terms described in the Creative Commons 3.0 Attribution License. Its head is the menu's way back to Android.
- Clawd, the test program's crab, is the mascot of [Claude Code](https://claude.com/claude-code) and belongs to
  Anthropic, which neither made nor endorses Zygone. His poses here come from his own animations.

## License

[GNU General Public License v3.0 or later](./LICENSE). Copyright (C) 2026
[ravindu644](https://github.com/ravindu644).
