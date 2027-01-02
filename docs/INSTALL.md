# Getting started

From a rooted phone to a Linux desktop on its own screen. Every command is in the
[command line reference](USAGE.md).

## What you need

- **A rooted Android phone,** Android 10 or newer, with a touchscreen and a Volume Down key.
  `/data/local/zygone/bin/zygone check` tests all of that. The phones it ran on so far are in
  [Devices](DEVICES.md).
- **A [Droidspaces](https://github.com/ravindu644/Droidspaces-OSS) container that boots systemd or OpenRC,** with a
  desktop that speaks Wayland, or an X11 desktop together with Xwayland.

A few parts need more, and without them Zygone goes on without that part:

| Part | Needs | Without it |
|---|---|---|
| The menu's brightness while Android's UI is on | Android 12 | The row reads "-". During a takeover it works from Android 10 |
| Each picture waits until the screen took the one before | Android 12 | A desktop faster than the screen draws pictures that are never shown |
| The refresh rate that a [takeover](TAKEOVER.md#the-refresh-rate) holds | Android 12 | The phone keeps to its own rate there |
| Android's touch boost, a faster CPU under a finger | Android 11, and a phone maker that ships the newer power service | No boost |
| The volume keys on the desktop's own volume, and Power for the desktop, without a takeover | `/dev/uinput` and a Linux kernel 4.5 or newer | The keys stay Android's: the two volumes stack, and Power locks only Android |
| The GPU held fast while the desktop is in use | A MediaTek, Snapdragon or Exynos GPU: Zygone's `check` command names it | The GPU's own pace. On a Mali-G57 a dragged window went 52 frames a second against 85: see [Devices](DEVICES.md#dragging-a-window) |

## Install

Get `zygone-vVERSION-COMMIT.zip` from the [releases page](https://github.com/ravindu644/zygone/releases)
(`SHA256SUMS` has its checksum), install it in KernelSU, Magisk or APatch as a module, and reboot. The module
puts `zygone` in `/data/local/zygone/bin/zygone` and starts its daemon at every boot.

That path is not on the PATH. Every command but `/data/local/zygone/bin/zygone help` needs root, so open a
root shell and type it whole. Check the phone, then show Clawd, Zygone's own test program:

```
/data/local/zygone/bin/zygone check   # can this phone do it? changes nothing
/data/local/zygone/bin/zygone clawd   # shows Clawd, the test program, for 30 seconds
```

With no ✗ under MUST HAVE in `check`, go on ([check](USAGE.md#check) explains each line). If Clawd runs in
and dances, the phone's side works. Volume Down held for 5 seconds ends him sooner.

**By hand,** with a root solution other than KernelSU, Magisk or APatch: unzip the zip. `bin/zygone` is the
64-bit program and `bin/zygone-armhf` the 32-bit one. Put the one you need where the module would, and start
the daemon:

```
adb push bin/zygone /data/local/tmp/
adb shell
su
mkdir -p /data/local/zygone/bin
mv /data/local/tmp/zygone /data/local/zygone/bin/zygone
chown root:root /data/local/zygone/bin/zygone   # the file is still adb's, and root runs it
chmod 755 /data/local/zygone/bin/zygone
/data/local/zygone/bin/zygone daemon
```

Nothing starts the daemon at boot then: run the last line again after each one. To build it yourself, see
[TOOLCHAINS.md](../TOOLCHAINS.md).

## The daemon at boot

The module's boot script starts the daemon before Android's UI, and writes how it went into the module's
description:

- **`🟢 Daemon running (PID N)`:** it runs, and its socket and pipes are in `/data/local/zygone/guest`.
- **`🔴 Not started:`** and the reason, such as `Zygone needs Android 10 or newer, and this is Android 9 (API
  28)`. See [Troubleshooting](TROUBLESHOOTING.md#the-module).
- **`⏳ Starting the daemon`:** the boot script did not finish. Its own log is `/data/local/zygone/boot.log`.

Droidspaces starts its boot containers only once Android has finished booting, so the daemon is always there
first.

## The first desktop

1. **[Give the container the screen](DESKTOPS.md#give-the-container-the-screen)** in Droidspaces, and
   [install a desktop](DESKTOPS.md#install-a-desktop). Both once.
2. **Start the container** in Droidspaces, or restart it. The phone's screen switches to the desktop, and
   touches go to it. From now on this happens whenever the container starts, at boot too.
3. **Back to Android:** tap the bar on the screen's right edge, then Android, then Back to Android, or hold
   Volume Down for 5 seconds. The desktop waits, and [the app](#the-app) or `/data/local/zygone/bin/zygone show` brings it
   back. Logging out of the desktop gives Android back too, and the desktop stays down until the container starts
   again.

Android runs on underneath, apps and notifications included. One container's desktop is shown at a time. To
give the phone to Linux alone, read [Takeover](TAKEOVER.md).

### Locking the phone

Press Power. The phone goes to sleep and Android locks itself, as without Zygone. Press it again and the desktop is back:
it is on top of everything of Android's, the lock screen included. Android asks for its PIN when you go back to it.

So whoever wakes the phone gets the desktop, unless that locks itself too. Power tells it to, if it does not run as root:
see [locking the desktop](INPUT.md#locking-the-desktop).

## The app

After Back to Android, the desktop is one tap away with Zygone's companion app. It has no screen of its own: its icon and
its Quick Settings tile both bring the desktop back.

1. Install `zygone-app-vVERSION-COMMIT.apk` from the [releases page](https://github.com/ravindu644/zygone/releases).
   It needs the module.
2. Allow it root: in KernelSU, turn on Superuser for Zygone in the manager.
3. Open the Quick Settings, edit them, and drag the **Linux** tile in.

On a locked phone the tile asks for the unlock first. When no desktop comes, a message says why: see
[Troubleshooting](TROUBLESHOOTING.md#messages-from-the-app).

## Uninstall

Uninstall the app like any other. Remove the module and reboot. Its uninstall script ends the daemon and removes
`/data/local/zygone`. Installed by hand:

```
/data/local/zygone/bin/zygone stop
rm -r /data/local/zygone      # the program, its log, and the settings it kept
```

Zygone puts nothing into a container. What you added yourself:

- **In Droidspaces:** turn **Zygone display** off, or delete the
  [bind mount](DESKTOPS.md#the-bind-mount-by-hand).
- **In the container:** disable and delete the `zygone-desktop` service, and delete
  `/usr/local/bin/zygone-desktop` and the [sound](SOUND.md) file.

---

Next: [Desktops](DESKTOPS.md)
