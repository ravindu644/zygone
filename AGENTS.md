# AGENTS.md

Instructions for AI coding agents working in this repository. `CLAUDE.md` is a symlink to this file.

## What this is

Zygone turns a rooted Android phone's screen into a Wayland socket. Its daemon, started at boot by the module,
keeps one standard socket in a folder on the phone, which a guest gets with a bind mount: a Droidspaces
container, or a chroot. Whatever the guest runs connects to it, and the picture goes to the panel through
SurfaceFlinger, not an app, on top of Android's UI or instead of it. The companion app only brings it back.

**The guest decides what runs.** Zygone never starts a desktop, names one, or carries a patch or a setting
for one. A fix for KWin or Xwayland belongs here only when Zygone broke the Wayland protocol.

Read next: [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) for how and why, [ROADMAP.md](ROADMAP.md) for where
we are, [docs/DEVICES.md](docs/DEVICES.md) for what ran on which phone.

## Build and test

```
make               # output/zygone, the one file for the phone
make armhf         # output/zygone-armhf, the same for a 32-bit ARM kernel
make app           # output/zygone-app-*.apk, the companion app in app/: a tile and an icon that run `zygone show`
make check         # builds for this machine, runs the server on a fake panel against stock clients
make check-asan    # the same with ASan and UBSan
make format        # clang-format over src/ and tests/
```

Clone with `--recurse-submodules`. Tool versions, the setup script for Debian 13 that CI also runs, and how a
release is made are in [TOOLCHAINS.md](TOOLCHAINS.md).

A single test, by hand:

```
make host
output/host/fake-panel /tmp/w 1080 2340 90 /tmp/image &     # ends 2 seconds after its last window
WAYLAND_DISPLAY=/tmp/w any-wayland-program
```

`/tmp/image` is then the last frame, and `tests/image.py` reads it. Debug there, not on a phone.
A new `.c` file goes into its list in the `Makefile`. There is no wildcard.

## Five builds in one

| Platform | Is | Compiler |
|---|---|---|
| `static64`, `static32` | the `zygone` program for a 64-bit and a 32-bit ARM kernel, on the phone | musl, static |
| `android64`, `android32` | `libzygone.so`, which `app_process` loads | NDK |
| `host` | the tests | this machine's |

`src/server/` is built for all but `static64` and `static32`, so it uses no Android header outside `android.c`, `layer.c`
and `speaker.c`.
`payload.c` packs the jar and both libraries into the program. `app_process` decides which library is
used: the Galaxy A01 runs 32-bit Android on a 64-bit kernel.

## On a phone

Run `adb devices` first, every time. Serials and what each phone may be used for are in `.local/ENV.md`,
which git ignores. Ask before any run of `zygone takeover`, on any phone. It closes every open app. The
program goes where the module puts it, by a rename, so a running daemon keeps its old file:

```
adb push output/zygone /data/local/tmp/
adb shell "su -c 'mkdir -p /data/local/zygone/bin && mv /data/local/tmp/zygone /data/local/zygone/bin/ && chown root:root /data/local/zygone/bin/zygone'"
adb shell "su -c '/data/local/zygone/bin/zygone check'"
adb shell "su -c '/data/local/zygone/bin/zygone stop; /data/local/zygone/bin/zygone daemon'"
adb shell "su -c '/data/local/zygone/bin/zygone clawd 10'"
```

**Logs are not proof.** On the night this began, SurfaceFlinger reported 90 fps over a black panel three
times. A picture counts when someone saw it on the panel, or when a screenshot's pixels were checked. A
screenshot needs `su` once Android's UI is stopped, and it says nothing about the backlight.

## Rules that keep people safe

These are choke points. Bypassing one is a bug.

- `take_over()` and `give_back()` in `src/android/takeover.c` are the only code that stops or starts
  Android's UI. The watcher process there must outlive everything else.
- `input_open()` in `src/input/input.c` is the only place that takes the touchscreen. It refuses when there
  is no Volume Down key to get it back with.
- Android must not take what happens during a takeover for a broken phone. It counts starts of `system_server`
  and crashes of system services, and answers with a reboot, a rollback of system updates, or a factory reset.
  Never let a service crash in a loop in a test, and read both counters before and after every run.
- The guest is not trusted. Its messages are read only by the server, which runs as the system user, never
  as root. Every loop or recursion over what a client sent has a limit (`MAX_DEPTH`). A new request a
  client can make gets an attack in `tests/hostile.c`.
- Zygone never enters a guest, and never reaches into one through `/proc/PID/root`. Its files live in its own
  folder, `HOST_DIR` in `src/include/guest_files.h`, which a container gets by a bind mount that Droidspaces
  makes. Each client is let in by the root daemon, by its PID namespace (`let_in()` in
  `src/session/session.c`), before the screen process sees it.

## Gotchas

- The panel loses its backlight level when SurfaceFlinger turns it off and on, which it does whenever
  Android's UI ends. `/sys/class/backlight` may still show the old level.
- Drivers may skip a backlight write that equals the last one, so `Backlight.set()` goes through 0.
- Read the screen's size before the UI stops. `wm` and `settings` need `system_server`.
- Setting `debug.sf.boot_animation` to 0 also hides the animation on the way back, so `give_back()`
  starts it.
- `dumpsys SurfaceFlinger --latency` keeps 127 frames: at 90 Hz read it more than once a second.
- A frame rate needs a client started the way its desktop starts it. See "A number from a test is only as
  good as the test" in `findings.md`.
- A dragged window measures the desktop, not its clients. Count a client's own frames too. See the lines that
  begin with "18 Dec, M14" in `findings.md`.

## Commits

- `make format` before committing any `.c` or `.h` change.
- Sign off every commit: `git commit -s`.
- Never add a `Co-Authored-By:` trailer for an AI agent, or a session link.
- Prefixes: `server:`, `session:`, `android:`, `target:`, `tests:`, `build:`, `docs:`, or `feat:`, `fix:`,
  `refactor:`, and `fix(security):` for anything security related.
- Linear history. Never push, and never create a remote, without being told to.

## Style

**No em-dashes.** Use a comma, a full stop, or rewrite the sentence.

**No ASCII banner comments.** The SPDX lines at the top of each file stay.

**Comments sound like a person.** Say why, or what breaks without it. Skip comments that restate the code.

**Ten lines that work beat a hundred that do the same thing.** Before writing anything: does it need to
exist, is it already here, does the platform do it? A shortcut with a known limit gets a comment:
`shortcut: <the limit>, <when to change it>`.

Docs state only what is in the code or was seen on a device. A claim without a source does not go in.

## Docs

User pages have one job each and end with a Previous/Next footer. The chain is the order of the README's
table: [Getting started](docs/INSTALL.md), [Desktops](docs/DESKTOPS.md), [GPU](docs/GPU.md),
[Touch, mouse and keyboard](docs/INPUT.md), [Sound](docs/SOUND.md), [Takeover](docs/TAKEOVER.md),
[Command line reference](docs/USAGE.md), [Troubleshooting](docs/TROUBLESHOOTING.md), [Devices](docs/DEVICES.md),
[Benchmarks](docs/BENCHMARKS.md).

- A fact lives on one page, and the others link to it. A setting for the guest goes on Desktops, and its
  measurement on Devices.
- A command or option that changes in `usage()` changes in the command line reference in the same commit.
- A page that is added or moved gets its neighbours' footers and the README's table in the same commit.
- `docs/ARCHITECTURE.md`, `docs/research/`, `findings.md`, `ROADMAP.md` and `TOOLCHAINS.md` are for developers
  and stay out of the chain.

## Keeping this file useful

Anything that took more than two tries becomes one line under Gotchas. Small problems that are not fixed
right away go into [findings.md](findings.md), one line each. Keep this file under 150 lines.
