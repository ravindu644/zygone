# Architecture

## How it works

Think of how a GSI puts pictures on the screen. One Android system image runs on old phones with a
framebuffer and on new phones with DRM, because it never opens either. SurfaceFlinger hands its layers to
the vendor's composer service, and that service owns the display device. Zygone stands where an app would,
and lets the vendor do the hard part:

1. **Picture.** `zygone` keeps a Wayland socket in `/data/local/zygone/guest`, and a container sees it at
   `/run/zygone/wayland-0` through a bind mount. Behind it, a small Wayland server runs as Android's system
   user in `app_process`, and gives each frame to SurfaceFlinger as a layer. The vendor's composer puts it
   on the panel, as it does an app's.
2. **Touch and keys.** `zygone` opens the touchscreen and reads the phone's keys in `/dev/input`, and takes the
   touchscreen and the volume keys from Android while the guest is shown. The server reads the touches and sends
   them to the desktop as Wayland touch, or as a touchpad's pointer. Volume Down held gives everything back.
3. **Sound.** The guest gets a pipe, `/run/zygone/speaker`. PulseAudio or PipeWire writes into it, and the
   server plays it through Android's AAudio.
4. **OpenGL, for a guest that asks for it.** Mesa in the guest sends its OpenGL to the socket `/run/zygone/virgl`,
   and a server on the phone draws it with the phone's own driver.
5. **Takeover.** A takeover stops `zygote`, and with it Android's apps and `system_server`. SurfaceFlinger
   and the composer keep running, so the panel stays the vendor's to drive.

No app draws any of this. The companion app in `app/` only runs `zygone show`, for its icon and its Quick Settings
tile, and has no part in the picture, the touches or the sound.

So the same file runs on every phone it was tried on, these among them ([Devices](DEVICES.md) has the rest):

| Phone | Kernel display driver | Composer service |
|---|---|---|
| Galaxy A16 5G, MediaTek | DRM | AIDL composer3 |
| Galaxy M14, Snapdragon | DRM | not recorded |
| Galaxy S10, Exynos | framebuffer | HIDL 2.2 |
| Galaxy A01, 32-bit Android | framebuffer | HIDL 2.1 |

- **"SurfaceFlinger still needs the kernel's display node."** It does, and it has it. Zygone never opens
  `/dev/dri/card0` or `/dev/graphics/fb0`: SurfaceFlinger and the composer keep them the whole time.
- **"Taking the display over reboots MediaTek phones."** Zygone does not take the display device over. It
  stops Android's apps and keeps Android's display stack, and the A16 is a MediaTek Dimensity phone.
- **"Is it Halium?"** No. Halium loads Android's vendor libraries into a Linux system through libhybris.
  Zygone loads nothing of Android into the guest: the guest runs stock packages, and Android stays as it is.

## The path of a picture

```
 guest (container or chroot)       zygone daemon, root                  Screen, system user
 KWin, Xwayland, any client  --->  /run/zygone/wayland-0     --->  Wayland server in app_process
                                   = /data/local/zygone/guest       (each client's fd, by CONTROL_CLIENT)
                                   bound in; admits each client       | copies the changed pixels
                                   by its PID namespace               v
                              panel <-- vendor composer <-- SurfaceFlinger layer
```

The vendor's composer service owns the display device, whether that is DRM or a framebuffer. SurfaceFlinger
speaks to it in whatever version it has. Zygone stands where an app would, so it needs no code for either.

## The processes

| Process | Runs as | Does |
|---|---|---|
| `zygone daemon` | root | keeps the folder and the socket, lets each client in, takes over on request, grabs the touchscreen, watches Volume Down |
| `zygone.Screen` in `app_process` | system (1000) | the layer, the Wayland server, the backlight. Only during a visit |
| VirGL's process, also named `zygone daemon` | root | starts a server for each program on the `virgl` socket. See [below](#virgl) |
| `zygone-virgl`, one for each program | 2980 to 2995, each its own | draws that program's OpenGL with the phone's driver, and ends with it |
| the watcher | root | only exists during a takeover. Stops the container, empties the network and brings Android back if `zygone` dies |
| the stand-in | system | only exists during a takeover. Answers for services that went with Android, so that nobody waits for them |
| Clawd's start screen | root | the daemon's own child at a takeover's start, for up to 90 seconds. A client of the socket like any other |

`zygone` and the screen process share a socket pair (`src/include/control.h`). When `zygone` ends, the screen process
does. When the screen process ends, the visit does, and the daemon waits for the next one.
Neither ever waits for the other for good, or nobody would hear Volume Down: the screen process never waits for
room, and `zygone` waits a second, after which it takes the screen process for hung and ends the visit.

None of them may go with the app that started `zygone`, a terminal on the phone or Droidspaces' app. So
`zygone daemon` first calls `leave_app_groups()` (`src/core/proc.c`), before it forks anything that stays. `takeover`
and `clawd` start the daemon through the same code when none runs:

- **SIGHUP is blocked,** and left out of the visit's `signalfd`. A takeover kills the terminal app, its
  terminal hangs up, and its foreground job would end. Seen on a Pixel 8a. So a closed terminal, or an
  `adb shell` that drops, no longer ends a visit: Ctrl+C, `zygone stop` and Volume Down do. Blocked, not
  ignored: what `zygone` starts, the guest it boots among them, gets the usual hang-ups.
- **`zygone` leaves the app's cgroup,** into `zygone.monitor`, as Droidspaces' monitor does
  (`ds_cgroup_join_monitors()`). Android kills an app by its group when it is swiped away, stopped or
  reclaimed, and a root program the app started is in that group. Where the group is, from AOSP's
  `libprocessgroup`:

  | Android | An app's group |
  |---|---|
  | 10, 11 | cgroup v1: `cpuacct` (`/acct`), or `memory` (`/dev/memcg/apps`) |
  | 12 to 15 | cgroup v2 (`/sys/fs/cgroup/uid_N/pid_M`), and v1 `memory` `apps` on some phones |
  | 16, 17 | cgroup v2, under `/apps` or `/system` |

  So `zygone` joins `/sys/fs/cgroup/zygone.monitor` where there is a v2 root, and then any hierarchy in
  `/proc/self/cgroup` whose path still has an app's `uid_N` in it. On the A16 and the A01 a force-stopped
  app took `zygone` with it before, and not after. No phone with Android 10 or 11 was tried.

## The daemon and its folder

Zygone never enters a guest. Its daemon keeps its files in a folder of its own on the phone, and a container
gets the folder with a bind mount. All of it is in `src/session/session.c`, unless named otherwise.

- **At boot.** The module's `post-fs-data.sh` runs `zygone daemon`. It tests Android's version and
  `app_process`, takes the lock, unpacks the screen process, and forks. The child makes the files and says
  `ok` through a pipe. The parent then exits 0, or 1 with the reason on standard error, and the script writes
  that into the module's description. SurfaceFlinger is not tested here, and `setprop` is never called on this
  path: Android's UI does not exist yet at post-fs-data, and KernelSU, Magisk and APatch all warn that
  `setprop` there deadlocks the boot. Droidspaces starts its run-at-boot containers only after
  `sys.boot_completed` (`service.sh:91-94` of its boot module, at [`e7ccc295`](https://github.com/ravindu644/Droidspaces-OSS/commit/e7ccc295ac921849a316d877aafc070b511988ff)), so the files are always there
  first.
- **The folder** is `/data/local/zygone/guest` (`HOST_DIR` in `src/include/guest_files.h`), `0755`, made once
  and never removed by the daemon. In it: `wayland-0` and `virgl` (`0666`), the pipes `speaker` (`0666`) and `control`
  (`0622`). The socket is bound
  as `.wayland-0`, listened on, and renamed last, after the others (`make_files()`), so a
  desktop that starts the moment it appears finds everything. A clean stop removes the four files and keeps the folder.
  The modes let a container's own users in. On the phone, SELinux keeps everyone but root out: the folder is
  `system_data_file`, and on the Galaxy S10 (enforcing, 22 December 2026) `adb shell`'s `u:r:shell:s0` was
  refused even a `stat` of the socket.
- **The bind** is Droidspaces', `/data/local/zygone/guest` to `/run/zygone`: its `--zygone`, which it saves as the
  container's `enable_zygone`, or `bind_mounts` and `-B`. A takeover starts its container with `--zygone`, and with `-B`
  where Droidspaces has no such option or Anland's display is on (`container_start()` in `src/target/container.c`).
  A container that restarts gets the same folder
  again, with the socket still listening, so nothing has to be made again. Until 22 December 2026 Zygone forked
  a child into the guest's namespaces to make the files in the guest's own `/run`, and a guest that restarted
  took the socket with it (`findings.md`).
- **The gatekeeper.** The daemon `accept4()`s every client itself, as root (`let_in()`). `SO_PEERCRED` gives
  the client's pid as the phone sees it, and the inode of `/proc/PID/ns/pid` is its PID namespace (`ns_of()` in
  `src/session/owner.c`). Every Droidspaces container has a namespace of its own, since its init is its PID 1;
  the phone and its chroots share the init's. The first client of a visit fixes the owner (`owner_admit()`).
  A client of the same namespace is handed on, and one of another is closed with the log line `refused pid N:
  its PID namespace A is not the one shown, B`. The daemon's own start screen is let in without fixing an
  owner. The owner is released when the visit ends. A kernel built without `CONFIG_PID_NS`, as stock GKI ones
  are, has no `/proc/PID/ns/pid`: every process counts as one guest there (`one_ns()`), and the log says so. A
  namespace that is there and cannot be read is refused, with the error in the log. `tests/owner.c` tests these
  rules with a child in a PID namespace of its own, and with a `/proc` that has none.
- **The GPU's file** is borrowed only from a pid the gatekeeper let in this visit, and whose PID namespace is still
  the owner's (`send_gpu()`): a namespace alone is not enough, as a chroot's is every app's.
- **Clients by fd.** The screen process, the system user, has no listening socket on a phone, and could not
  read another process's namespace. The daemon sends each client it let in over the control pair in a
  `CONTROL_CLIENT` message (`send_fd()` in `src/core/proc.c`), and the server calls `wl_client_create()`
  (`server_add_client()`). `server_create()` with a listening fd of -1 means "clients come by fd";
  `tests/fake_panel.c` keeps its own socket.
- **Sound** has no owner. The speaker is one pipe, and any guest with the folder may write into it.

## VirGL

Mesa's `virpipe` driver in the guest sends OpenGL commands over a socket, and
[virglrenderer](https://gitlab.freedesktop.org/virgl/virglrenderer) draws them with OpenGL ES. Zygone builds its server
for Android's own `libEGL.so` and `libGLESv2.so` (`src/virgl/server.c`), so the vendor's driver does the work and the
guest needs no GPU device. The finished picture goes back into the guest's memory, and from there to the compositor
like any other in shared memory.

- **A process of its own takes the clients** (`src/session/virgl.c`). The daemon is busy for up to a minute in a
  takeover, and Mesa ends a program that cannot reach its server. The daemon holds the socket open as well, so programs wait
  in its queue while a process that died is started again.
- **One server for each program,** so that one guest's program cannot crash or read another's. It has a user of its own, no groups, no
  capabilities and `no_new_privs`, and the client is its descriptor 3. Root reads nothing that a guest sent.
- **16 at most.** Each took 50 to 100 MB on the Galaxy A16. The next program waits until one ends, and the log says so.
- **ANGLE by itself.** The first program has the phone's driver tried in a process of its own (`virgl_driver()`). When it
  fails or crashes, every server takes the ANGLE that Android ships, OpenGL ES on the vendor's Vulkan, and the log
  says so. A driver that starts and draws wrong is not noticed.
- **A few lines of upstream's are changed** as it is built, each with its reason in the `Makefile`.
- **The log** has each server's start and end. What virglrenderer itself says goes to logcat, tag `zygone`, as a guest
  decides how much that is.

Any guest with the folder may use it: like the speaker, it has no owner.

## A takeover, through the daemon

`zygone takeover [-n NAME]` starts the daemon if none runs, writes `takeover NAME` (or `takeover`) into
`/data/local/zygone/request`, and sends it `SIGUSR2`. `SIGUSR2` with no request is `zygone show`. To either, the daemon
writes its answer into `/data/local/zygone/answer`, which the command prints, before Android's UI stops and
may take the terminal with it.

1. A takeover that runs already is refused.
2. While a desktop is shown, a request without a name takes over for that desktop. One with a name is taken
   only for the container whose desktop is shown, found by its init's PID namespace through `droidspaces pid`,
   and that container restarts. Any other name is refused: `another guest's desktop is shown, end it first`.
3. Otherwise `takeover_allowed()`, then `take_over()` in `src/android/takeover.c`, which stops Android's UI.
   The start screen starts as the daemon's child, and with a name the container is stopped if it runs and
   started with `droidspaces -n NAME -B /data/local/zygone/guest:/run/zygone start`
   (`container_start()` in `src/target/container.c`).
4. When a container started with `-n` restarts during the takeover its clients leave and the visit ends. The daemon
   keeps Android's UI stopped, reads Volume Down itself, and waits up to 40 seconds (`RESTART_SECONDS`) for a client.
   The files never moved, so nothing is made again. Without a name there is no init to tell a restart from a log out
   by (`restarting()`), and Android comes back when the visit ends.
5. Volume Down, Back to Android, a log out, `zygone stop`, or 40 seconds with nobody connected end it:
   `give_back()` stops the container first, and the daemon serves as before.

`take_over()` and `give_back()` stay the only code that stops or starts Android's UI.

## A visit, step by step

1. Something connects, and the daemon lets it in as above. It tests SurfaceFlinger, reads the screen's size,
   starts the screen process, and hands it the client.
2. More clients from the same guest are let in and handed over during the visit.
3. The first window with a picture: the server sends `SCREEN_PICTURE`. `zygone` grabs the touchscreen, and
   answers with its descriptor. The layer becomes visible.
4. The visit ends when no window has been there for 2 seconds (10 during a takeover, `EMPTY_MS` and
   `EMPTY_BOOTED_MS`), when its clients leave before a window, on `stop`, and in a takeover on Back to Android or
   Volume Down held. The touchscreen and the UI go back first.
   Then `zygone` waits again. The daemon sees that the clients left only when something wakes it, up to 2 seconds
   later. That may be the next client, which then stays in the socket's queue and gets a visit of its own.
   Without a takeover Back to Android and Volume Down hide instead: `CONTROL_HIDE` makes the screen
   process hide its layer, give up the touchscreen and the devices, and ask for no frames, while `zygone` lets
   go of its grab; the guest stays connected. `zygone show` sends `SIGUSR2`, and the visit goes on with a new
   grab and `CONTROL_SHOW`.

While the guest is shown its desktop owns the volume. The volume keys reach it as `KEY_VOLUMEUP` and
`KEY_VOLUMEDOWN` taps on its `wl_keyboard`, which the seat offers even with no keyboard plugged in, and
`CONTROL_PIN` has the screen process set Android's media volume on the speaker to its top step through
`AudioSystem`, and put back what was there on hide and at the end. So the desktop's 100 % is the phone's,
and nothing goes past what Android allows. `AudioSystem` writes only audioserver's copy, which Android's media
starts at, and `AudioService` never hears of it. So with Android's UI up the level put back is `AudioService`'s
own, its `volume_music_speaker` setting: audioserver's copy may still be a pin that a killed screen process
left. In a takeover audioserver's copy is all there is, and the restart of `system_server` pushes its levels
anyway. For the same reason a visit ends by closing the control socket, so that `serve()` returns and puts the
level back, and the screen process gets SIGTERM only if it has not ended 2 seconds later. Without a takeover
the keys are taken from Android: `input_take_keys()` grabs each button device, and what it carries besides the volume keys
and Power goes on to Android through a `/dev/uinput` copy with the same name and ids, so the same key layout. The copy's
`phys` is `zygone`, and `input_open()` skips it. No uinput: the keys stay Android's, and there are two volumes as before.
Headphones are not pinned, since Android's hearing limit for them is in `AudioService`.

Power without a takeover is `CONTROL_POWER`. The screen process, the system user, then has Android itself put the phone to
sleep, or wake it (`Screen.sleepOrWake()`): `PowerManager.goToSleep()` with the power button's own reason, so Android
locks by the same settings as always. Turning only the panel off, as a takeover does, would keep the processor awake, and
a Zygone that died would leave a dark phone. `GO_TO_SLEEP_FLAG_NO_DOZE` leaves out the always-on display, which is a
picture of SurfaceFlinger's with the guest's layer on top. The wake lock is let go meanwhile, so a phone that a call wakes
goes back to sleep, and the first touch takes it again. The guest gets a tap of `KEY_SCREENLOCK`, not of `KEY_POWER`:
Plasma answers that with its logout screen, and GNOME suspends. A desktop that connects as root gets neither. In a
takeover, where Power is `CONTROL_SLEEP` and only the panel goes off, the guest gets the same tap.

The menu's brightness never goes through `zygone`. The screen process sets it itself through Java's
`Screen.brightness()`: with Android's UI up through `IDisplayManager.setBrightness()`, so Android keeps it as its
own setting and its brightness controller does not undo it; during a takeover straight to the panel with
`Backlight.set()`, and the power key's wake uses that level. The menu's percent is on Android's own slider curve
(`BrightnessUtils`' hybrid log-gamma), so 94 percent in the menu is 94 percent in Android's slider. The camera
area is a setting like zoom: `zygone` keeps it in `cutout`, passes it at start, and `CONTROL_CUTOUT` makes
`panel_camera()` give the glass the camera's lines or take them back, followed by the same resize a zoom makes.

### On a monitor

With `zygone show monitor` the guest's layer goes on a monitor, and Android keeps the phone's panel. There is one
way for every phone, the one Android's own `DisplayManagerService` uses. `dumpsys display` has a line for each
display it runs, with a type: `EXTERNAL`, or `HDMI` on Android 10. `screen_read()` takes the first of those, with
SurfaceFlinger's id for it and the mode it runs at. What Android draws there says nothing about the size: up to
Android 13, and on a phone that only mirrors, it is the phone's picture, upright in the middle.

Each display shows one layer stack, a number, and a projection says which part of it goes where. `Monitor.java` gives
the monitor a stack of Zygone's own, `0x5a47`, with nothing in it but the guest's layer, dot for dot, through
`setDisplayLayerStack()` and `setDisplayProjection()` of `SurfaceControl.Transaction`. Both are the same in AOSP from
Android 10 to 17. So Android's mirror is not scaled, covered or stopped: the monitor looks at something else, and
Android does not know. That has three ends:

- **Android writes its own again** when something changes there, such as a phone that turns while it is mirrored.
  `Monitor.watch()` hears of each change from `DisplayManager` and writes Zygone's over it, and does so every two
  seconds too, for what a phone maker's own display code may do without telling. When
  the monitor's id has no display any more the cable is out: `SCREEN_UNPLUGGED`, which does what Back to Android does.
- **Android turns the monitor off when the phone sleeps,** as it does every display. SurfaceFlinger keeps a power for
  each, so `Monitor` turns this one on again with `SurfaceControl.setDisplayPowerMode()`, and the phone's own screen
  stays off. Android tells of the change some milliseconds before it does it, and the monitor is black from its off to
  Zygone's on: so Zygone writes its on every 5 ms for a while then. A partial wake lock keeps the processor awake,
  where a guest on the phone holds one for the screen.
- **Android would never give it back by itself,** since it writes only what changed by its own count. `dumpsys display`
  prints that count, so `monitor_release()` has it written as it is there, and the monitor turned off if Android has
  it off, from a process of its own: a stack stays when whoever set it is gone. The file `on-monitor` tells the next
  daemon of one that was killed meanwhile.

A window of Android's own, such as a `Presentation`, was the other way. The window manager refuses one from a process
that the activity manager did not start, which the screen process is.

The guest moves while it runs: hidden as for Back to Android, then `CONTROL_SHOW` with the other screen's id and size,
and its windows are told. The menu's Move asks for that with `SCREEN_MOVE`. Whether a monitor is there it asks each time
it opens, `SCREEN_MENU`, since `zygone` reads it from `dumpsys display`. `layer_size()` gives the layer a new black picture behind the others, since Android cuts
them to it. The id is made of the monitor's EDID and the port, so the file `monitor` knows it again.

`zygone` takes no touchscreen, no volume key and no hold on the rotation for a monitor, only the mice and keyboards.
Android's density for one is a television's, so the size in millimetres comes from what the monitor says of itself,
and is 96 dots an inch where that is missing or makes no sense. The pictures still go by the clock of the phone's own
panel, `AChoreographer`'s. While that is off, SurfaceFlinger makes one up, a tick every 16 ms.

A takeover that began during a visit and ends on Volume Down is followed by 5 seconds in which nobody can
connect, so a desktop that restarts itself does not take the panel right back.

Settings take one of two ways in. `zygone mouse`, `touchpad`, `rotate`, `auto-rotate`, `orientations`, `scale` and
`refresh` write their number into a file in `/data/local/zygone` and send the running `zygone` `SIGUSR1`. A line in the guest's
`/run/zygone/control`, which is `/data/local/zygone/guest/control` on the phone, is read by the server
(`settings.c`), which drops whatever is not exactly a setting and sends `SCREEN_SETTING`, only the last of each
kind in 50 ms, so that a flood cannot keep `zygone` writing. `zygone` checks the range again and writes the same file. After a command it sends
the kept settings to the screen process, after a line in the pipe or a tap in the menu only that one, and the screen
process applies them at once.

`refresh` is for takeovers alone. `CONTROL_SHOW` and `CONTROL_WAKE` carry it beside Android's fastest rate, and the
screen process asks SurfaceFlinger which rates the panel has. `Power.pinRefreshRate()` allows one of them alone, with
the call system_server sets its own limits with, measures what the panel really does, and steps it again if it is wrong.

Auto-rotate reads the accelerometer in the screen process, on a thread of its own (`tilt.c`), and only while the
guest is seen. `tilt.h` makes a turn of it once one way up has lasted 0.3 seconds. The screen process sends that as
`SCREEN_TILT`, and `zygone` takes it as a setting if auto-rotate is on and the orientation is not left out. The
sensor service lives in system_server. In a takeover `takeover.c` starts the same one as Android's own program
`/system/bin/sensorservice`, with `sensors.so` (`src/android/sensors.cc`) preloaded, which answers what it would
ask system_server. It ends before Android's UI starts.

## The server

`src/server/`, about 10,000 lines on libwayland. It offers `wl_compositor` 6, `wl_subcompositor`, `wl_shm` 2,
`xdg_wm_base` 6, `wl_seat` 9 with touch (and a pointer once a mouse is plugged in, a pen is used or the touchscreen is
a touchpad,
`touchpad.c`, whose swipes, pinches and holds go out through `zwp_pointer_gestures_v1` 3, `gestures.c`), one
`wl_output` 4, `wp_presentation`, `wp_viewporter`, `wp_fractional_scale_v1`, `wp_single_pixel_buffer_manager_v1`,
`zwp_pointer_constraints_v1` (its locks are never turned on), `wl_data_device_manager` 3, and `zwp_linux_dmabuf_v1` 4
on a phone with a render node.

- Every window gets the whole panel. A desktop is one window.
- A window that draws at a whole scale, up to 8, gets the panel in its own units, and its pixels are the panel's. So a desktop's
  own scale setting works, in whole numbers.
- Copy and paste works between clients (`data.c`): the client whose window has the keyboard is offered the
  selection, and the bytes go through a pipe from one client to the other. Drag and drop does not: each window has
  the whole panel, so a drag has no other client's window to land on, and a desktop drags between its own windows
  itself. A source given to `start_drag` is cancelled at once. A source keeps at most 64 mime types of up to 255
  bytes, and the rest are not offered.
- The mouse's cursor is shown at its own scale, not the window's: a desktop that scales itself draws it for that
  scale already.
- A guest with a GPU may send `linux-dmabuf` buffers, linear ones. What can be seen of a window made of them goes to
  SurfaceFlinger as it is, from the topmost surface that covers the space windows are told to fill (above Zygone's
  keyboard while it is up) up: each surface on a layer of its own, up to `MAX_SHOWN`, all in one transaction, so
  they change on the same refresh, and SurfaceFlinger or the display
  blends them (`direct.c`, and `layer.c` for how). That is how a nested KWin 6.7 and later draws: a client's buffer on
  an underlay or overlay subsurface, and its own picture, with a hole where the underlay shows, above or below it. The
  bottom layer is shown as opaque: our window under it is black, and premultiplied ARGB over black is its own colour.
  A layer that is taken away gets a 1x1 buffer of ours, so the guest's comes back with Android's fence. The mouse
  cursor is then a small layer of its own.
- A layer with alpha goes to Android as RGBA_8888 that our GPU drew from the guest's memory, alpha kept, never as the
  guest's BGRA: the A16's MediaTek composer blends BGRA_8888 with alpha red and see-through on its own planes, and
  RGBA_8888 right, as Android's apps have it (`findings.md`, 21 Dec). DroidDeck does the same. Opaque layers stay the
  guest's own memory. The guest gets a copied buffer back when our GPU is done with it, not when Android is.
- The memory is BGRA, and before Android 16 Android is told so. From 16 it is told the format is gralloc's own
  (0x22): the first Skia of Android 16 ends SurfaceFlinger whenever it draws BGRA with its GPU, and nothing safe
  tells that Skia from a fixed one (`findings.md`, 20 Dec). Who reads the label: Skia takes 0x22 as RGBA; libnativewindow
  passes any label on; the mapper decides. Gralloc5 (Android 15 and 16) skips its format check for 0x22. ARM's Mali
  gralloc compares the label with the format the handle says it was asked for, and Google's build of it compares only
  the memory's format. So where 0x22 is refused, `requested_at()` asks the mapper which of the handle's ints is the
  asked-for format, and that int says 0x22 too. Where nothing passes, the picture is copied.
- Shown that way, at most three of a surface's buffers are out at once: the one on the panel, and two that the panel
  has not given back yet (`MAX_LEAVING`, counted in transactions). A client that has four, as wlroots and Mesa do, keeps one to draw into.
- A picture is shown when the guest's GPU is done with it. Most kernel drivers put a fence on the buffer for that.
  Adreno's does not, so `kgsl.c` asks it for one on the client's own last job, through the client's own open file,
  which root borrows with `pidfd_getfd()`. A GPU that does not finish holds the panel for 1 s (`FENCE_MS`), and then
  the picture is copied as it is: SurfaceFlinger never gets a buffer whose fence is open. A copy is waited for in place,
  so for 250 ms at most (`COPY_FENCE_MS`).
- Everything else is drawn by the CPU into one of four pictures of our own, and only where something changed: each
  remembers what it missed while the others were shown (`ring.c`). They are memory that is "written rarely", which
  the phones here do not keep in the CPU's cache. The window's own buffer is cached on the Galaxy M14, and Android
  made it agree with the cache at each lock and each post: 16 of the 22 ms a frame took there.
- Android shows the newest picture it has when a refresh starts, and drops one that came before it in the same
  refresh: given at once, 47 of 1,075 were never seen. Both our layers have backpressure on, the one for our own
  pictures and the one for a guest's shown without a copy (`layer.c`, Android 12 and newer), as Android's own
  windows do, so SurfaceFlinger keeps the later picture for the next refresh. On the Galaxy M14 the guest's layer
  lost 66 to 330 of about 1,700 pictures in 20 seconds without it. Waiting for
  SurfaceFlinger's answer instead cost a refresh now and then, and `ASurfaceTransaction_setOnCommit()`'s answer froze
  it under a screenshot (`findings.md`, 20 Dec).
- A client hears that it may draw its next picture before this one is copied, so both work at the same time.
- The panel gives the pace. One frame goes out for each of its refreshes, and with it the answers that let a client
  draw the next (`server.c`). Android says when a refresh starts (`AChoreographer`, on a thread of its own in
  `android.c`). The first frame of a refresh goes out as it comes: held for the next refresh, a client that needs a
  little more than one refresh would get every second one. If the clock says nothing for 100 ms, frames go on
  without it.
- With no window left, the last picture stays, so a desktop that restarts a part of itself does not flash.

- A turned or scaled panel (`zygone rotate`, `zygone scale`) is made here. `struct panel` keeps the glass as
  it is, and `panel_view()` gives the size the guest sees: the glass turned and divided by the zoom. Windows
  and `wl_output` are told that size, and a finger is turned and divided back in `seat.c`. On a phone each
  layer is shown turned and stretched by SurfaceFlinger (`on_glass()` and the transform in `layer.c`), so no
  picture is turned by the CPU.
- A stretched picture is blurred, so above 100 percent the client hears the zoom as `wp_fractional_scale_v1`
  (`fractional.c`) and may draw the glass's own pixels in the size it was told. Shown without a copy, that is all:
  one of its pixels is one of the glass's. For the CPU's copy, `lock()` gives pictures `density` percent of the
  panel's size, the glass's from the first such window on, until the zoom changes or a window that did not ask
  comes to the top. `wl_output.scale` stays 1: a client that answers it sets a buffer scale, which here means that
  it scales itself. Who listens, and why this one: [scaling.md](research/scaling.md).

- A pen on the screen (`seat.c`) is a mouse that is where its tip is: no pressure or tilt, which `wl_pointer` cannot
  tell. While it is in range the touchscreen is not listened to, as libinput does it, because the hand that holds it
  rests there, and touches under way are taken back with `wl_touch.cancel`. That ends a second after the pen's last
  word, so one whose driver never says that it left cannot take the touchscreen away.

- Zygone's menu (`menu.c`, designed in `docs/research/menu.md`) is two layers of its own above everything: a
  handle on the glass's edge, `panel->button`, and the page it opens, `panel->menu`, which is over all of the glass
  and in its own pixels. What is on that page and where is one list, `menu_page()`'s, which is drawn, touched and
  tested, and the page is drawn straight into the picture that Android shows, only where it changed. They are drawn with
  `draw.c`'s shapes and the splash's font, premultiplied, and moving the handle only moves its layer. `seat.c` gives
  them a finger that goes down on them before the guest or the touchpad sees one, because a guest that turned
  or scaled itself may have broken its own touch (`docs/research/guest-rotation.md`). `pointer.c` gives
  them the buttons of a mouse and of a real touchpad too. The guest still hears where the mouse is, as one that draws its
  cursor into its own picture (Weston, Sway without a cursor plane) would leave it standing at the last place it heard
  of. Over the page and the keyboard, which cover the guest's cursor, `menu_pointer()` shows an arrow of Zygone's own on
  a layer above them all, `panel->pointer`, and a cursor surface of the guest's is left out. One that the
  touchscreen or a pen moves is the guest's everywhere and passes behind them (`pointer.behind`): in touchpad mode a
  click opened the menu, whose every touch is a tap on it, and nothing moved the mouse any more. That one stays above
  the keyboard, and goes there when the keyboard comes (`pointer_resized()`), or nobody would see where it is. A key asks for a
  setting the way a line in the control pipe does, and the change comes back the same way. Until it has, the page shows
  what was asked for, and for a second at most. Where the handle was put is kept as a setting too, and so is that
  somebody found the way back from a setting, which no line in the pipe can change.

- Zygone's keyboard (`osk.c`, designed in `docs/research/osk.md`) is a third layer, `panel->keyboard`, docked
  at the bottom, above the guest's cursor. Its keys go through `keyboard_key()`, the path a plugged-in keyboard takes,
  so a client reads them with the US keymap it was given. Each finger on it is its own, for a layer key held
  while another finger types. While it is up, `toplevel_configure()` tells windows the height above it and
  the menu's handle stays above it. It is the server's alone: the menu's Input tab shows it without a round trip
  through `zygone`, and each visit starts with it hidden.

It knows its panel only through `struct panel` (`panel.h`): `android.c` is a SurfaceFlinger layer,
`tests/fake_panel.c` is a file.

## The GPU's clock

A phone's GPU governor goes by load. A desktop whose frame takes a little more than one refresh misses it and
waits for the next, so a slow GPU is only about 60 percent busy, and the governor keeps it slow. Android does not
leave its own apps to that while someone uses the phone: a touch makes `InputDispatcher` ask the power HAL for
`setBoost(INTERACTION)` every 100 ms, which many vendors turn into a floor under the GPU's and the CPU's clocks, and
MediaTek's libgui reports each app frame to its GED governor. Neither reaches a guest. Zygone holds the
touchscreen, and a guest's frames never pass through libgui.

So the screen process says when the guest is in use, a frame or a touch, at most every 100 ms (`active()` in
`android.c`). On a touch it sends the same `setBoost(INTERACTION)` (`Power.java`). `zygone`, which is root, puts a
floor under the GPU's clock in the node the vendor's own boost uses, and writes back what was there 250 ms after the
guest went still or the visit ended (`floor.c`). `zygone check` names the node.

| SoC | Node | Floor |
|---|---|---|
| MediaTek | `/sys/kernel/ged/hal/custom_boost_gpu_freq` | `0`, the fastest step |
| Qualcomm | `/sys/class/kgsl/kgsl-3d0/min_clock_mhz` | `max_clock_mhz` |
| Exynos | `/sys/kernel/gpu/gpu_min_clock` | `gpu_max_clock` |

The floor is the top clock. A lower one would cost less power, and has not been measured.

The CPU has the same trouble with the menu: a tap is a few milliseconds of work on a thread that was asleep, which the
scheduler puts on a slow clock. While the menu is there, `zygone` gives the screen process's main thread a floor of its
own, `sched_setattr()` with a utilisation of 1024 (`floor_thread()`). It counts while that thread runs, and no clock is
held while it sleeps. A kernel that has none (the A01's 4.9) says so in the log, once.

## Why not

- **Raw DRM or a framebuffer.** Every vendor's driver is different, and Zygone would own the differences.
- **The composer service directly.** It has two interface generations and needs its own buffers, vsync and
  fences. SurfaceFlinger already does all that, and it can stay when the UI goes.
- **SurfaceFlinger from C++.** The symbols are private and change with almost every Android release. The
  Java classes change far less, and the pixels do not pass through them.
- **Anland's protocol.** It is good, and the prototype used it. But every desktop needs a patch for it.
