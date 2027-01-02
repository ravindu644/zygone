# Devices

What ran on which phone, and what was measured there, from real runs only. "Seen" means on the panel by a
person, "pixels" means a checked screenshot. The guest settings behind these runs are on
[Desktops](DESKTOPS.md) and [GPU](GPU.md).

| | Galaxy A16 5G | Galaxy A01 | Galaxy S10 | Galaxy M14 | POCO F6 |
|---|---|---|---|---|---|
| Model | SM-A166P | SM-A015G | Exynos 9820, custom ROM | SM-M145F, Snapdragon 680, Adreno 610 | `peridot_in`, Adreno 735 |
| Android, its vendor part | 15, 13 | 12, 12 | 15, 12 | 15 | 16 (`BP2A`), HyperOS 3.0.2 |
| Android is | 64-bit | **32-bit** | 64-bit | 64-bit, kernel 5.15 without user namespaces | 64-bit |
| Kernel display driver | DRM | framebuffer | framebuffer | DRM | |
| Composer service | AIDL composer3 | HIDL 2.1 | HIDL 2.2 | | |
| Android draws at | 1080x2340, 90 Hz | 720x1520, 60 Hz | 1080x2280 on a 1440x3040 panel, 60 Hz | 1080x2400, 90 Hz | |
| Zygone's `check` | ok | ok | ok | ok | |
| Clawd, Android's UI on | pixels, 89.5 fps | pixels, 59.9 fps | pixels, 54.5 fps | | |
| Clawd, takeover | seen | seen | seen | seen | |
| XFCE, stock Xwayland | pixels; in a takeover touch, scrolling, two fingers, Volume Down seen | | in a takeover, the same seen | used by hand, 56 fps | |
| Plasma 6.3.6 | on Mali through PanVK and Zink, used by hand; 90 Hz in a takeover | | on Mali through PanVK and Zink, used by hand | stock KWin, OpenGL on `FD610`, 77 to 85 fps at 90 Hz | |
| Plasma Mobile 6.3.6, takeover: touch, on-screen keyboard, Wi-Fi by NetworkManager, YouTube in Firefox | | | | used by hand | |
| Phosh 0.46 (phoc on wlroots 0.18.2), drawn by the GPU | | | | used by hand | |
| Hyprland 0.57.2 on Arch Linux, Android's UI on | | | on Mali through PanVK and Zink, the wheel too: pixels. It asks for no touch, so fingers need [touchpad mode](INPUT.md#the-touchscreen-as-a-touchpad) | | |
| Sound during a takeover, from PulseAudio | heard | | heard | heard | |
| Sound from PipeWire | played, the desktop as root and as a user | | | | |
| [A desktop that is not root](DESKTOPS.md#a-desktop-that-is-not-root), Debian 13, with sound | XFCE, Plasma and Plasma Mobile in an unprivileged container, VirGL from the user's programs | | | XFCE in a privileged container, on Turnip | |
| A crashed desktop [started again](DESKTOPS.md#when-a-desktop-ends) | Plasma, Plasma Mobile and XFCE as a user, the start program or Xwayland killed; Plasma Mobile given up after 5 restarts | | | XFCE as root, its session or Xwayland killed; given up when it failed at every start | |
| A container that boots after Android is gone: XFCE, NetworkManager joins Wi-Fi, Docker starts | pixels, used by hand | | pixels, used by hand | | |
| A plain chroot, Alpine 3.25.1: foot, weston 16 with its desktop shell, a VirGL program in it | | | | pixels | |
| OpenGL through [VirGL](gpu/virgl/README.md), Zygone's own server: XFCE, Wayland programs, a takeover | pixels, `virgl (Mali-G57 MC2)` | pixels, `virgl (Adreno (TM) 505)`, 32-bit server, single programs | pixels, `virgl (Mali-G76)`, single programs | pixels, `virgl (Adreno (TM) 610)`, single programs and inside Plasma Mobile | |
| glxgears on stock Xwayland, Mesa on the CPU, unprivileged Ubuntu 24.04 container | | pixels, about 305 fps | | | |
| The desktop [on a monitor](USAGE.md#show), Android on the phone | | | seen with a television, Plasma included, also while the phone slept | | |
| [Auto-rotate](USAGE.md#auto-rotate) | in a takeover | | with Android's UI on | | |
| The [refresh rate](TAKEOVER.md#the-refresh-rate) picked in a takeover | 60 and 90 Hz, measured, and Plasma was told each time | | | | |
| A GPU desktop's picture | as Android layers, see [A picture in layers](#a-picture-in-layers) | | drawn by its Mali when stacked, else copied by the CPU | shown without a copy | copied: its mapper refused the guest's memory (`validateBufferSize(...) failed: 3`) |
| Android 16's SurfaceFlinger with a GPU desktop shown | | | | | rebooted the phone on 1.1.2 or 1.1.3, see `findings.md`; no reboot on 1.1.5, reported by its owner |

Zygone's GPU now draws memory the mapper refuses into pictures of its own. That way was checked on the M14
forced into it, not on the F6.

Reported by their owners:

- **OnePlus Pad 2 Pro** (`OPD2413`, ColorOS 16): `zygone refresh 144` in a takeover, measured at 143.98 Hz, above
  Android's own limit of 120 there.
- **Xiaomi Pad 7 Pro** (`muyu`, HyperOS 3.0.11): bspwm in landscape, shown without a copy with a patched Mesa
  ([lfdevs' #154](https://github.com/lfdevs/mesa-for-android-container/pull/154)), and copied without it.

Not tested anywhere: Android 11, and the older HIDL lights service. Android 10 ran in an emulator only. The phones in our
own hands are Samsungs, and the others are their owners'.

## Dragging a window

A finger drags a window round in a circle for 6 seconds, twice, with KWin's window snapping off. Frames as
SurfaceFlinger showed them. How to run it and why it beats a benchmark score: [Benchmarks](BENCHMARKS.md).

Galaxy M14, stock Plasma 6.3.6 at scale 2, Dolphin, drawn by the GPU and shown without a copy, Android's UI
on:

| Panel | Frames a second | One refresh apart |
|---|---|---|
| 60 Hz | 59.0 and 59.9 | 99 and 100 percent |
| 90 Hz | 77 to 85 | 84 to 95 percent |
| 90 Hz, the GPU's lowest clock raised by hand from 320 to 1,115 MHz | 81 to 89 | 89 to 99 percent |

The 90 Hz rows are five sessions of one afternoon; two runs of one session differ by up to 5. At 90 Hz the GPU
sets the pace: KWin waits for the GPU to finish a picture before it starts the next, and the phone keeps the
GPU at its lowest clock at about 60 percent load.

Galaxy A16, Plasma 6.3.6 drawn by PanVK and Zink, Android's UI on:

| GPU clock | Frames a second | One refresh apart |
|---|---|---|
| MediaTek's governor alone, 390 to 570 MHz | 52 and 54 | not measured |
| fixed at 1,072 MHz by hand | 87 and 85 | not measured |
| Zygone's floor | 84.5 and 86.2 | 93 and 96 percent |

Plasma Mobile's home screen under Zygone's floor: 88.9 fps, 99 percent one refresh apart on the A16 in a
takeover; 89.8 fps, every frame one refresh apart on the M14, whose power HAL has no `INTERACTION` boost, so
there the floor is all of it.

Galaxy S10, Debian 13, KWin 6.3, Dolphin: 57.4 to 59.7 fps and 96 to 100 percent one refresh apart.

## A desktop with alpha

KWin 6.6 and later draws its desktop in ARGB8888 with no opaque region. Zygone now shows such a desktop as if
it were opaque instead of copying it. Galaxy M14, Arch Linux, KWin 6.8.4, lfdevs' Mesa, glmark2 in Plasma,
about 32 seconds a run:

| | Frames | Zygone's screen process |
|---|---|---|
| Copied | 758 and 763 | 98 percent busy |
| Shown as if opaque | 2,615 and 2,863 | 28 and 29 percent busy |
| Debian 13, KWin 6.3.6 | 2,883 | 18 percent busy |

## A picture in layers

KWin 6.7 and later, nested in Zygone, stacks its picture: a client's buffer on an overlay or underlay, with a
hole in KWin's own picture. Zygone shows each picture of the stack as an Android layer of its own.

Galaxy A16, Arch Linux, KWin 6.8.4, Plasma with konsole printing, 8 seconds a phase, frames shown:

| | Upright | Turned 90 | Turned back | Zygone's server thread |
|---|---|---|---|---|
| Before: copied after a turn | 237 | 54 | 56 | 98 percent busy after the turn |
| As Android layers | 247 | 251 | 245 | 4 to 7 percent busy |

The GPU was about 7 points busier. The A16's MediaTek composer blended BGRA_8888 with alpha red and
see-through (seen in a video only; screenshots looked right), and shows RGBA_8888 right, so a layer with alpha
goes as RGBA_8888. Galaxy M14, the same test: 182, 178 and 173 frames, unchanged.

Galaxy S10: its gralloc sizes buffers past the guest's dma-buf, so Android takes none of the guest's pictures.
A stack is drawn by its Mali from the dma-buf into RGBA_8888 pictures; a single picture stays on the CPU's
copy, which beat every way through the GPU there. Arch Linux, KWin 6.8.4, Plasma with glmark2, 32 seconds:

| | Frames | Zygone's server thread |
|---|---|---|
| Copied by the CPU | 1,642 and 1,626 | 96 percent busy |
| Drawn by its Mali | 1,807 and 1,818 | 13 percent busy |

## Copied pictures

Clients that send plain pixels, 90 Hz, a terminal window of XFCE on stock Xwayland dragged in a circle.

| | M14, into the window's buffer | M14, into pictures of our own | A16, into the window's buffer | A16, into pictures of our own |
|---|---|---|---|---|
| XFCE, frames a second | 38.7 and 39.2 | 89.8 and 89.6 | 84.1 and 83.6 | 84.5 and 84.4 |
| One refresh apart | 1 percent | 100 percent | 97 and 96 percent | 97 percent |
| Zygone's thread for one frame | 25 ms | 6.4 ms | 4.7 ms | 3.0 ms |

The M14 ran Android's UI on, a window of 817x485; the A16 a takeover, 1430x818. On the M14, 16 of the 22 ms a
frame of Clawd took went to the kernel cleaning the CPU's cache for the window's buffer. On the A16 Xwayland
needs more than one refresh for about one frame in eleven, which is what is missing to 90.

## The guest's Mesa settings, measured

Galaxy M14 (Adreno 610), with the Mesa and the variables on [Turnip](gpu/turnip/README.md). The release that ran
there on Debian 13 is `mesa-27.0.0-devel-20261129-r1`.

`MESA_DRI3_DISABLE_PRESENT_WAIT_FENCE=0` makes programs wait for their own GPU work before they hand a picture
to the desktop. Without it KWin showed Firefox's old frames now and then, a frame counter going back 4 times
in 400 frames, by up to 9. With it, not once in 2,000 after the page had loaded, for 5 percent fewer frames a
second.

`DMD_VA_BO_SYNC=0` switches off a cache flush in that Mesa (its commit [`406c855703`](https://github.com/lfdevs/mesa-for-android-container/commit/406c855703729224ee9eb2cbe9334f687167f99d), `fd6_texture_state` calling
`kgsl_bo_sync_to_gpu`) that costs 3.6 ms a call on KWin's main thread, twice per new client picture. Plasma
Mobile's splash, Android's UI on, 90 Hz:

| | The client's frames | KWin's time for a frame |
|---|---|---|
| Flush on, the default | 45 to 46 fps, every second refresh | 15.7 ms |
| `DMD_VA_BO_SYNC=0` | 80 and 81 fps | 2.5 ms |

A dragged window brings no new client picture, so the drag numbers above never showed this. Not tried with the
flush off: video through the fork's video bridge, which the flush is there for.

## The guest's GPU is the guest's business

Zygone takes plain pixels and does not care who made them. Galaxy A16, unprivileged Debian 13 container with
no GPU device inside, XFCE on stock Xwayland, `glmark2 -s 900x900`:

| Scene | VirGL, on the phone's Mali | llvmpipe, on the CPU |
|---|---|---|
| build | 96 fps | 94 fps |
| refract | 49 fps | 8 fps |
| terrain | 25 fps | 3 fps |

VirGL was Zygone's own server, on 25 December with Android's UI on. The CPU's numbers are from an earlier day.

The same phone, `es2gears_wayland` straight on Zygone's socket at 1080x2340, with the panel recorded meanwhile: one ran at 48
to 50 fps, two at 35 to 38 each, and 18 at once at 5 to 6 each, of which 16 had a server at a time. On llvmpipe one ran
at 68 to 90. With Android's UI gone, in a takeover, one ran at 53. Two in windows under KWin ran at 81 and 87, their
colours checked by pixels. Alpine 3.23's stock Mesa 25.2.7, in a container without a GPU device, drew too.

The Galaxy S10, Debian 13, `glmark2-es2-wayland -s 900x900`: `refract` 59 fps, `build` 98, `terrain` 31. On the CPU 2, 55
and 1, but through Zink on llvmpipe, which that Mesa took by itself, so not to be compared with the table. Full-screen
gears ran at 59 either way, on its 60 Hz panel, and four at once at 30 to 32 each.
The Galaxy A01, Ubuntu 24.04 with stock Mesa 25.2.8: full-screen gears at 30 to 35 fps against 44 to 51 on the CPU, four at
once at 11 each, and `glxgears` at 700x700 on Xwayland at 58 to 60.
The Galaxy M14, Debian 13: `refract` 18 fps, `build` 47, `terrain` 10. On the CPU 3, 82 and 1, through Zink again. Full-screen
gears ran at 40 to 49 against 61 on the CPU, four at once at 20 each, and one inside Plasma Mobile at 26 to 38. Turnip
is there for that GPU too, and this is not a comparison with it.

On Android's ANGLE in place of the Mali's OpenGL ES driver, `glmark2-es2-wayland -s 900x900`: `refract` 37 fps against 43,
`build` 95 against 101, `terrain` 29 against 21.

## Long runs, hiding, curved glass

- **Half an hour,** Galaxy A16, a takeover, XFCE with a YouTube live stream in Firefox, 31 minutes: sound in
  every measurement after the stream began, Zygone's screen process 139 to 141 MB, the container's programs
  1053 MB after 5 minutes and 1262 MB at the end, processor 45 to 47 C, battery 59 to 54 percent, no crashes.
- **Hidden,** Galaxy A16, Plasma on Mali with `vkcube` under KWin: shown, KWin 51 % of a core and the Mali
  19 % busy; hidden, KWin 0 % and the Mali 8 %, Android's own UI. A program that does not wait for frames
  goes on while hidden: glxgears on Xwayland on the A01, 310 fps.
- **Curved edges,** Galaxy S10: touches on the curve land about 2 mm in (16 to 26 pixels of 1080), the best 9
  from the left and 7 from the right, so a desktop's last 20 pixels are hard to hit there. The A16's flat
  glass does not show it.

## Trying a new phone

Two minutes, with a desktop shown and Android's UI on. Each step found a bug on somebody's phone.

1. Press Power, wait a few seconds, press it again. The desktop is back and takes touches.
2. In a root shell, `screencap -p /sdcard/zygone.png`. Android stays up, and the picture's colours are the
   panel's.
3. Open Zygone's menu from the screen's edge and tap a tab or two.
4. Back to Android in the menu's Android tab, then `/data/local/zygone/bin/zygone show`. The desktop comes back as it
   was.
5. Send `/data/local/zygone/log` and what `logcat -d -s zygone` prints. In the second, the line that begins with
   "the guest's memory" or "this phone" says whether a GPU desktop is shown without a copy on this phone.

If Android's UI restarts or the panel goes black, also send what `logcat -b crash -d` prints and the newest
file in `/data/tombstones`.

---

Previous: [Troubleshooting](TROUBLESHOOTING.md) | Next: [Benchmarks](BENCHMARKS.md)
