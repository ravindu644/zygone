# Command line reference

Every command and option of `zygone`. For a first run, read [Getting started](INSTALL.md) instead.

The module installs it as `/data/local/zygone/bin/zygone`, which is not on the PATH. Every command but `help`
needs root. Most of the time nobody types any of it: the module starts the daemon at boot, and a container's
desktop connects by itself.

```
Usage: zygone [options] <command> [args]

Commands:
  check                     Check whether this phone can do it, changing nothing
  daemon                    Serve the screen: its socket and pipes go in
                            /data/local/zygone/guest, and a desktop that
                            connects is shown. The module runs it at boot
  takeover                  Stop Android's UI and show the desktop. -n NAME:
                            that container starts, or restarts, with the folder
                            bound in
  clawd [SECONDS]           Show Clawd, the test program, 30 seconds at first
  show                      Show the desktop again after Back to Android
  stop                      End the daemon, and a takeover with it
  status                    Say whether the daemon runs, and where its log is
  help                      Show this help

Settings:
  mouse PERCENT             The mouse's speed, 10 to 1000, 150 at first
  touchpad on|off           The touchscreen moves the mouse. Or tap it with four
                            fingers
  rotate 0|90|180|270       Turn the picture clockwise. The desktop sees a screen
                            of that shape
  scale PERCENT             Show the picture larger, 50 to 300, 100 at first. Below
                            100, smaller and sharper

Options:
  -n, --name=NAME           takeover: the Droidspaces container to start
  -f, --foreground          daemon: stay in the foreground
  -h, --help                Show this help

A container sees the screen when /data/local/zygone/guest is bound to
/run/zygone in it: a bind mount in its Droidspaces settings. Its desktop
connects to /run/zygone/wayland-0. One container's desktop is shown at a time.
Back to Android in the menu, or Volume Down held for 5 seconds, ends a takeover;
without one, Android shows again and the desktop waits for 'zygone show'.
Settings are kept, and a running zygone changes at once.
```

`zygone` with no command prints the same.

## How it works

- **One daemon runs at a time.** `/data/local/zygone/bin/zygone daemon` while one runs says `already running,
  pid N`, and the other commands talk to the one that runs.
- **A container sees the daemon's folder** when it is bound to `/run/zygone` in it: see
  [Desktops](DESKTOPS.md#give-the-container-the-screen). Zygone never enters a container. A chroot gets it the
  same way.
- **One guest's desktop is shown at a time.** The first program that connects decides whose the screen is, by
  its PID namespace (the phone and its chroots share one). A program from anywhere else is refused, with a
  line in the log, until that visit ends. Sound has no such rule.
- **A visit** begins when the first program connects. Its first picture is shown at once over Android's UI. It
  ends when no window has been there for 2 seconds (10 during a takeover), or on
  `/data/local/zygone/bin/zygone stop`.
- **Without a takeover**, Back to Android or Volume Down held for 5 seconds only hides the desktop. It stays
  connected until [`/data/local/zygone/bin/zygone show`](#show) or the [app](INSTALL.md#the-app). While it is
  shown a short press of a volume key is the desktop's volume: see [Sound](SOUND.md#how-loud).
- **After a takeover of a desktop that was already shown ends on Volume Down,** nobody can connect for 5
  seconds, so a desktop that restarts itself does not take the screen right back.

## check

Reads only, and prints three groups, each line with a ✓ or a ✗ and, under a ✗, what it means:

| Group | Lines |
|---|---|
| **Must have** | `Android 10 or newer`, `SurfaceFlinger`, `app_process` (`/system/bin/app_process`), and `Screen size`, read with `wm size`. Without one of them Zygone does not start. |
| **Recommended** | `Touchscreen and Volume Down`, `Android 12 or newer`, `Touch boost`, `uinput on Linux 4.5 or newer`, and `GPU floor` (see [Architecture](ARCHITECTURE.md#the-gpus-clock)). [Getting started](INSTALL.md#what-you-need) says what each one costs. |
| **This phone** | The model, the kernel, whether the kernel's display side is `DRM` or `framebuffer`, how the backlight is set, whether Droidspaces is installed in `/data/local/Droidspaces`, and the GPU that [VirGL](GPU.md) draws with, while the daemon runs. |

`takeover` and `clawd` test the first three must-haves again, and stop with one line for each that is missing,
such as `Zygone needs Android 10 or newer, and this is Android 9 (API 28)`. `daemon` tests Android's version
and `app_process` only, since at boot SurfaceFlinger is not there yet; it tests SurfaceFlinger when a desktop
connects.

## daemon

```
/data/local/zygone/bin/zygone daemon        # goes to the background once its files are there
/data/local/zygone/bin/zygone daemon -f     # stays in the foreground and prints its messages
```

The module runs it at every boot ([Getting started](INSTALL.md#the-daemon-at-boot)). Run it by hand after
`/data/local/zygone/bin/zygone stop`. It makes `/data/local/zygone/guest` if needed, and in it the pipes
`speaker` and `control`, the socket `virgl`, and last the socket `wayland-0`, so a desktop that starts the moment
the socket appears finds everything. Without `-f` it prints `running, pid N, log in /data/local/zygone/log`
and returns 0, or why it failed and 1. The log starts empty each time.

## takeover

```
/data/local/zygone/bin/zygone takeover                   # Android's UI stops, for the desktop shown or the next one
/data/local/zygone/bin/zygone takeover -n "Debian 13"    # and Debian 13 starts, or restarts if it runs
```

Starts the daemon first if none runs. Prints `taking over`, `taking over for NAME` or `taking over, for the
desktop that is shown` and returns 0, or a `refused:` line and returns 1:

- `refused: a takeover runs already`.
- `refused: another guest's desktop is shown, end it first`: `-n` names another container than the one shown.
- `refused: there is no container 'NAME'`: write the name as Droidspaces shows it.
- `refused: the screen's size could not be read`: Android's UI has to be up.
- `refused: it is not safe now, see /data/local/zygone/log`: see
  [Troubleshooting](TROUBLESHOOTING.md#messages-from-zygone).

With `-n` Droidspaces starts the container with Zygone's folder bound to `/run/zygone` (its `-B` option, kept
in the container's settings), stopping it first if it runs. The rest is on [Takeover](TAKEOVER.md).

## clawd

`/data/local/zygone/bin/zygone clawd 60` shows him for 60 seconds, 30 without a number. Clawd is an ordinary
Wayland program that tests the whole path without a desktop. He connects to the daemon's socket, starting the
daemon first if none runs, and `clawd` ends with him. While a container's desktop is shown he is refused.

## mouse

`/data/local/zygone/bin/zygone mouse 60`: the mouse's speed in percent, 10 to 1000, 150 until set. Also sets
how fast one finger moves the mouse in touchpad mode. See [Touch, mouse and keyboard](INPUT.md).

## touchpad

`/data/local/zygone/bin/zygone touchpad on|off`: whether the touchscreen moves the mouse like a laptop's
touchpad. The gestures are on [Touch, mouse and keyboard](INPUT.md#the-touchscreen-as-a-touchpad).

## rotate

`/data/local/zygone/bin/zygone rotate 90` is the phone held turned left, as Android's landscape; `270` turned
right, `180` upside down, `0` upright again. Zygone turns the picture itself, and the desktop sees a panel of
the turned shape: 2340x1080 instead of 1080x2340, for example. Touch turns with it. Android's auto-rotate
is held while a desktop is shown, and given back after. Leave the desktop's own rotation setting alone; see
[Plasma](desktops/plasma/README.md#inside-plasma).

## scale

`/data/local/zygone/bin/zygone scale 150` makes everything 1.5 times as large; `75` smaller and sharper, since
the desktop gets more pixels than the glass; `100` as it is drawn. The desktop sees a panel of the glass's
size divided by the scale, stretched over the glass, so touch still lands right.

Above 100 a desktop is told the scale too, through Wayland's `wp_fractional_scale_v1`. One that listens draws the
glass's own pixels, so its text stays sharp:

| Desktop or program | Above 100 |
|---|---|
| Plasma with KWin 6.4 and later, GTK 4, Qt 6, foot | sharp |
| Plasma with KWin 6.3 (Debian 13), sway, labwc, Phosh, Weston, XFCE and all else through Xwayland, GTK 3 | stretched, a little blurred |

Where it is stretched, a desktop with a scale setting of its own is sharp with that and `scale 100`. Its 200 %
with `/data/local/zygone/bin/zygone scale 75` looks like 150 % with sharp text. `logcat -s zygone` says
whether the desktop asked for the scale.

## show

Shows the desktop again after Back to Android without a takeover, as it was. Prints `shown`, also when it was
shown already, and exits with 0. Otherwise it exits with 1 and says why: `no desktop is waiting`, `the desktop has
no window yet`, or `zygone is not running`. The [app](INSTALL.md#the-app) runs this command.

## stop

Ends the daemon and waits up to 200 seconds for it. During a takeover that stops the container it started and
brings Android back. The socket and the pipes go; the folder stays, so a container's bind mount still finds
it. Prints `stopped`, or `not running`.

## status

Prints `running, pid N, log in /data/local/zygone/log`, or `not running`.

## From inside the guest

The four settings, brightness and the camera area are also in [Zygone's menu](INPUT.md#zygones-menu). From a
terminal in the desktop, with no root, write one line into the pipe `/run/zygone/control`:

```
echo "touchpad on" > /run/zygone/control       # or off
echo "mouse 60" > /run/zygone/control
echo "rotate 90" > /run/zygone/control
echo "scale 150" > /run/zygone/control
echo "brightness 70" > /run/zygone/control     # 1 to 100, as Android's slider
echo "cutout on" > /run/zygone/control         # the desktop gets the camera's strip, or off
```

Same numbers as the commands. A line written while nothing is shown is read at the next visit. A wrong word or
a number out of range is ignored without a message. Any user of the guest may write into it.

## Where things are

In `/data/local/zygone`:

| File | What it is |
|---|---|
| `bin/zygone` | The program, put there by the module. |
| `guest/` | The folder a container sees as `/run/zygone`. Never removed by the daemon. |
| `log` | The daemon's messages since it last went to the background. It begins again when it is longer than 1 MiB. |
| `log.old` | The same from the daemon before this one, so after a crash that restarted the phone it is still there. |
| `boot.log`, `boot.err` | What the module's boot script did at the last boot, and what its `daemon` command said to it. |
| `lock` | Held while the daemon runs. It holds the process id. |
| `request`, `answer` | What a `takeover` command asked the daemon, and its answer. |
| `floor` | The GPU's lowest clock from before a desktop held it up, for the next daemon if this one is killed. |
| `mouse`, `touchpad`, `turn`, `zoom` | What the `mouse`, `touchpad`, `rotate` and `scale` commands kept, or the menu or the guest's `control` pipe. |
| `cutout`, `button` | "Use the camera area", and where the menu's bar was put. |
| `rotation` | Android's own auto-rotate setting, while Zygone holds it. |
| `zygone.jar`, `libzygone.so`, `virgl-server` | The screen process and the VirGL server, unpacked at each start of the daemon and removed at its end. |

In `/data/local/zygone/guest`, seen in the container as `/run/zygone`, the recommended place to bind it:

| File | What it is |
|---|---|
| `wayland-0` | The Wayland socket. Any user of the guest may connect, with `WAYLAND_DISPLAY=/run/zygone/wayland-0`, or its path where you bound the folder. |
| `speaker` | A pipe for sound. See [Sound](SOUND.md). |
| `virgl` | The socket of the VirGL server. See [GPU](GPU.md). |
| `control` | A pipe for settings. See [From inside the guest](#from-inside-the-guest). |

## Exit codes

| Code | Meaning |
|---|---|
| 0 | Done. For `status`: the daemon runs. For `daemon`: it runs now, also when it ran already. For `check`: everything Zygone must have is there. |
| 1 | It failed, or `zygone` is not root. For `status`: none runs. For `takeover`: the daemon refused, and the line says why. For `check`, `daemon`, `takeover` and `clawd`: something Zygone must have is missing. |
| 2 | The command line was wrong: one line says what, and names the closest command or option for a typo. |

---

Previous: [Takeover](TAKEOVER.md) | Next: [Troubleshooting](TROUBLESHOOTING.md)
