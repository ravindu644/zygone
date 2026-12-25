# Roadmap

Top to bottom. A milestone ends with its gate: the checks pass, it ran on the phones named, and **Ravindu saw
it on the panel**.

## 0. Foundation

- [x] Layout, Makefile for four platforms, pinned submodules, licence
- [x] `AGENTS.md`, architecture, device table, research
- [x] Tests on a fake panel, with and without sanitizers
- [x] A setup script for Debian 13, and the build and the tests after it, in a container that had part of
      the packages and the laptop's NDK
- [x] The same in a clean Debian 13, which is CI: every push to GitHub, in `debian:trixie` from a fresh clone
- [x] Gate: a fresh clone builds everything with one command, on this laptop and in Debian 13

## 1. The socket

- [x] Wayland server with shared memory buffers, windows, popups, subsurfaces, touch
- [x] `check`, `clawd`, `start`, `stop`, `status`
- [x] The socket inside unprivileged containers, SELinux enforcing
- [x] The panel stays on while a guest is shown
- [x] `--takeover` on the A16 and the A01, and the way back
- [x] `start` with a guest that connects later, and the panel going back when it leaves
- [x] Volume Down, on the A16
- [x] The way back without a crash of `system_server`, and without RescueParty counting it. Traced on the A16; the A01 is next.
- [x] Wi-Fi for the guest during `--takeover`: the container boots into an empty network and runs NetworkManager
- [x] The way back when the container stops under a running desktop
- [x] The way back when nobody asks for it, on the A16: `zygone` killed, the screen process killed, and 90 seconds
      without a desktop
- [x] The way back after logging out of XFCE
- [x] The way back after the cable is pulled (Ravindu, by 25 December)
- [x] Stand-ins for the services that others wait for, from the moment that Android stops
- [x] Gate: Clawd from a container on the A16 and the A01, each with and without Android, and on the S10
      with Android running. The table is in [docs/DEVICES.md](docs/DEVICES.md).

## 2. Real desktops, unpatched

- [x] XFCE through the guest's own Xwayland: on the A16 with touch, on the S10 in a takeover, on the M14.
      Not on the A01 yet.
- [x] Plasma and Plasma Mobile 6.3.6 with stock KWin, on the M14, drawn by its GPU. Drawn by a CPU: not tried.
- [x] Phosh 0.46, phoc on wlroots 0.18, on the M14. cage, labwc and sway come up at the panel's size.
- [x] What stock clients needed so far: a pointer, whole scales, `wp_presentation`, the size told a second
      time, and no more than three of their buffers out
- [x] `wp_viewporter`. Xwayland asks for it before it accepts `-fullscreen`, and a nested KWin 6.5 before it
      starts. On phones with KWin 6.8.4.
- [x] `wp_single_pixel_buffer_manager_v1`, which a nested KWin 6.5 also asks for. On phones with KWin 6.8.4.
- [x] `zwp_pointer_constraints_v1`, the last one a nested KWin 6.5 asks for. Locks and confinements are made
      and never turned on. On phones with KWin 6.8.4.
- [x] A clipboard, `wl_data_device_manager`, which foot needs to start. Copy and paste, no drag and drop. Foot starts
      with it on the A01. A paste was tested on this machine, with test clients only.
- [x] Gate: from distribution packages only, XFCE and Plasma on the A16, and one desktop on the S10
      (Ravindu, by 25 December)

## 3. Daily use

- [x] The power key turns the panel off and on during `--takeover`
- [x] USB mouse, plugged in while the desktop runs
- [x] USB keyboard, the same way: a Galaxy S10 that acted as one
- [x] The desktop starts below the camera notch, on the A16
- [x] The menu's More list: brightness on Android's slider curve, the camera's strip for the desktop, and Back to
  Android; also as `brightness` and `cutout` lines in the control pipe (A01, 19 December)
- [x] Sound, through a pipe and `audioserver`. Heard on the A16 during `--takeover`.
- [x] The volume keys. Volume Down held for 5 seconds leaves a takeover.
- [x] The volume keys are the desktop's while it is shown, with Android's media volume held at its top, and
  the power key passed on through uinput (A16, A01; 19 December)
- [x] The touchscreen as a touchpad, for desktops made for a mouse
- [x] A real touchpad, as in a keyboard cover, and a pen on the screen, as a mouse: "completely normal", says the owner
  of a OnePlus Pad 2 Pro (23 December)
- [x] Guest crashes, reconnects, logging out and in again, and a guest that restarts during `--takeover`
- [x] Settings on the phone itself: the pipe `/run/zygone/control` in the guest, and Zygone's menu behind a
      handle on the screen's edge. Both on the S10 with Plasma.
- [x] Rotation, by Zygone: the desktop sees a screen that is already turned (`zygone rotate`). XFCE on the
      S10, live and at the start, touch at each turn. A GPU's picture and the cursor turned: not seen yet.
- [x] Scales that are not whole numbers, by Zygone (`zygone scale`): XFCE on the S10 at 75, 100 and 150,
      taps included
- [x] A zoomed desktop is sharp, if it listens to `wp_fractional_scale_v1`: Plasma 6.8.4 on the S10 and the A16 at
      200, started there and changed live (23 December)
- [x] Gate: 30 minutes of use on the A16 (17 December, 31 of them logged), and Android comes back after killing
      `zygone`, the screen process, the guest's program and the container, and after pulling the cable

## 4. GPU buffers, on the Galaxy M14

- [x] `linux-dmabuf`, shown without a copy where the phone takes it, and else read by the CPU
- [x] Waits for the guest's GPU, although Adreno's kernel driver gives nobody a fence and nested KWin only flushes
- [x] Gate: Plasma with stock KWin on the GPU. It names `FD610`, the OpenGL driver for that chip. Turnip is Vulkan.
- [x] The same on the Galaxy A16, S10 and A01: which of them take the guest's memory? The A16 does, with a
      `vgem` module for a render node. The S10's gralloc pads RGB buffers past a dma-buf's end, so it copies.
      The A01 has no render node, so Zygone offers no `linux-dmabuf` there. See `findings.md`, 18 and 19 Dec.
- [x] Android 16 builds whose Skia aborts on a BGRA guest buffer: label 0x22 instead, and on MediaTek's Mali
      gralloc the handle's own requested format. Shown without a copy in Android 16 GSIs on the A16 and the M14
      (`findings.md`, 20 Dec)
- [x] Memory that SurfaceFlinger cannot use is copied, not handed to it
- [x] VirGL from Zygone's own server: OpenGL on the phone's GPU with stock Mesa. Seen on the A16, the S10, the
  A01 and the M14 (25 Dec)

## 5. Version 1.0

- [x] README, usage and troubleshooting pages
- [x] Releases from CI: a `v*` tag builds, tests and publishes the release
- [x] Gate: someone follows the README on a phone with nothing prepared. Others did, on phones of their own

## 6. What is left

- [x] A desktop from a plain chroot: weston 16 from Alpine 3.25, on the M14 (25 December)
- [ ] XFCE on the A01, in a takeover. Nothing larger than single programs ran there yet
- [ ] OpenGL programs inside Xwayland, with Xwayland on the GPU
- [ ] The S10 and the A16 brought up whole, picture and sound, with nothing but the units and the drop-ins from
      [docs/desktops](docs/desktops), [docs/gpu](docs/gpu) and [docs/sound](docs/sound)
- [ ] Linux on Samsung DeX: the guest on the external display, while Android keeps the phone's own panel

## Later

A microphone for the guest, off by default. Droidspaces ships the binary and shows a button. The screen turning by
itself, from the phone's sensors.

- **Back to the guest in one tap.** Without a takeover, Back to Android hides the guest and `zygone show` brings it
  back (done, 19 December). From Android itself a small app does it, with its icon and a Quick Settings tile (done,
  22 December). It is Zygone's own and not Droidspaces', as a chroot has no Droidspaces. Not a volume-key gesture:
  Android owns the keys while the guest is hidden, and Volume Up with Down is Samsung's accessibility shortcut.
- **A desktop's own brightness slider** is the guest's business: on the A16 KDE showed one that moved nothing, to
  be looked at in the rootfs builder. Zygone's menu sets the phone's (done, 19 December).
