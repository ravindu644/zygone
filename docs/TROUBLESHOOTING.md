# Troubleshooting

Symptom, then cause and fix. Read the log first: the daemon writes to `/data/local/zygone/log`, and what the
module did at boot is in `/data/local/zygone/boot.log`. After `/data/local/zygone/bin/zygone stop`,
`/data/local/zygone/bin/zygone daemon -f` prints the daemon's messages on the terminal instead.

## The module

**The description says `🔴 Not started:` and a reason.** The daemon did not start at boot. All it printed is in
`/data/local/zygone/boot.err`:

- `Zygone needs Android 10 or newer, and this is ...`, or `/system/bin/app_process, which Zygone's screen runs
  in, is missing`: this phone cannot run Zygone.
- `/data/local/zygone/bin/zygone is missing`: install the module again.
- A path in `/data/local/zygone` and a system error: the daemon could not make its folder or its files.

Once fixed, reboot, or run `/data/local/zygone/bin/zygone daemon`.

**The description stays at `⏳ Starting the daemon`.** The boot script ended before it knew. `boot.log` says
how far it got, and [`/data/local/zygone/bin/zygone status`](USAGE.md#status) whether the daemon runs.

## Messages from zygone

**`zygone needs root`.** Run it in a root shell.

**`already running, pid N`, or `zygone is already running, see 'zygone status'`.** One daemon runs at a time.
Nothing is wrong. `/data/local/zygone/bin/zygone stop` first to start it again.

**`refused: another guest's desktop is shown, end it first`.** `/data/local/zygone/bin/zygone takeover -n
NAME` while another container's desktop is on the screen. Log out of it, or hold Volume Down for 5 seconds, and
run it again.

**`refused: there is no container 'NAME'`.** Write the name as Droidspaces shows it, in quotes if it has a
space.

**`refused: it is not safe now, see /data/local/zygone/log`.** Android's crash guard has acted, and Zygone
will not stop Android's UI. The log has one of the `Android's UI stays on:` lines below.

**`cannot read the screen's size from 'wm size'. Is Android running?`** Zygone asks Android for the screen's
size when a desktop connects and before a takeover, so Android's UI has to be up. In a takeover the answer is
`refused: the screen's size could not be read`.

**`no touch: there is no touchscreen, or no Volume Down key to get it back with`.** The desktop is shown
without touch. Zygone only takes a touchscreen it can give back on Volume Down.

**`Android's UI stays on: RescueParty has already acted on this phone, and its next step can be a factory
reset. Reboot the phone first.`** Reboot and try again. See
[Takeover](TAKEOVER.md#what-keeps-android-from-taking-this-for-a-broken-phone).

**`Android's UI stays on: Android's crash recovery acted on this phone within the last hour of uptime, and two
more starts of its UI would take its next step, which can be a factory reset. Try again an hour after that.`**
Android 15 and newer. Leave the phone on and try later: a reboot starts the hour over.

**`Android's UI stays on: whether Android's crash recovery acted lately is not known here, see above.`**
Zygone could not read `/metadata/watchdog/mitigation_count.txt`, and the line above says why. It refuses
rather than guess.

**`warning: 'NAME' has no host networking. Nothing joins a network for it while Android is gone.`** Set the
container's network mode to host. See [what the container needs](TAKEOVER.md#what-the-container-needs).

**`the container 'NAME' did not start`.** Droidspaces did not start it within 40 seconds, and Android comes
back. Start the container by hand with Android's UI on and read what Droidspaces says.

## Messages from the app

**`Allow Zygone in your root manager, then try again`** The app has no root. In KernelSU, turn on Superuser for
Zygone in the manager.

**`Install the Zygone module, then reboot`** There is no `/data/local/zygone/bin/zygone`: see
[Install](INSTALL.md#install).

**`Zygone's daemon isn't running. Enable its module, then reboot.`** The module starts the daemon at boot. If it is
enabled and the phone was restarted, its description says what went wrong: see [The module](#the-module).

**`No desktop is waiting`** The daemon runs, and no desktop is connected, or it has no window yet. Start the container
or its desktop's service.

## The screen

**The desktop does not come up when the container starts.** `/run/zygone` in it is empty or missing:
[give it the screen](DESKTOPS.md#give-the-container-the-screen) and restart it. Or the daemon does not run: see
[The module](#the-module).

**The desktop does not come up after you set `DESKTOP_USER`.** As root in the container,
`journalctl -t zygone-desktop` says `DESKTOP_USER names no user of this container`: the name has a typo, or
[the user](DESKTOPS.md#a-desktop-that-is-not-root) was never created.

**The desktop does not come up on the monitor.** `/data/local/zygone/bin/zygone check` says `Monitor: none plugged in`
when Android runs none: the phone has to show a picture there by itself first, and some phones ask before they do.
If it has a size there, run `/data/local/zygone/bin/zygone show monitor`: a desktop goes there only when it is sent.

**The desktop on the monitor stutters.** Pictures go by the clock of the phone's own screen. If the monitor runs at
another rate, some are shown twice or not at all.

**The monitor stays black, or keeps an old picture, after Zygone was killed.** Start the daemon again, which gives it
back to Android, or pull the cable and put it back.

**The desktop crashed a few times and stays down.** After 5 starts in a minute systemd gives up. Once the cause is
fixed, as root in the container:

```
systemctl reset-failed zygone-desktop && systemctl start zygone-desktop
```

**Plasma or Plasma Mobile turns black, and only Zygone's handle is left.** KWin crashed and came back, but
`plasmashell` ended with it, and nothing starts it again. As root in the container:
`systemctl restart zygone-desktop`.

**A desktop is not shown, and the log says `refused pid N: its PID namespace A is not the one shown, B`.**
Another guest's desktop has the screen, and one is shown at a time. The phone and its chroots count as one
guest, so Clawd is refused while a container's desktop is shown, and the other way round. Log out of the shown
desktop, then restart the refused one.

**Nothing is shown, not even Clawd, and the log says `its PID namespace 0 is not the one shown, 0`.** Zygone
1.4.0 and older refuse every program on a kernel without PID namespaces, such as a stock one with temporary
root. Update Zygone.

**The desktop is gone after Back to Android.** Without a takeover it only waits: tap [the app](INSTALL.md#the-app)
or its tile, or run `/data/local/zygone/bin/zygone show`.

**Holding Volume Down does not go back to Android.** It takes 5 whole seconds. The key is the desktop's volume too, and
a shorter hold only turns that down a step. The quicker way is the bar on the screen's edge, then Android, then Back to Android.
If 5 seconds do nothing either, look for `Volume Down` in `/data/local/zygone/log`: Zygone writes it whenever a hold was
long enough. If it is missing, [report it](#report-a-bug).

**The power key brings up the desktop instead of the lock screen.** The desktop is on top of the lock screen too. Android
is locked under it, and the desktop can lock itself: see [Locking the phone](INSTALL.md#locking-the-phone).

**The desktop's lock screen takes no password.** Its user has none: in a root shell of the container, `passwd NAME` gives
it one. A desktop that runs as root may refuse root's too, and only a restart of the container ends that: see [Locking the
desktop](INPUT.md#locking-the-desktop).

**The desktop does not come back right after a takeover ended on Volume Down.** Nobody can connect for 5
seconds after that. Restart its service then, as root in the container: `systemctl restart zygone-desktop`.

**Two desktops start at once.** The units from before `zygone-desktop` are still enabled beside it.
[Delete them](DESKTOPS.md#from-the-units-of-before), then restart the container.

**XFCE has the wrong size, 1280x960.** It saved Xwayland's size at its start as its display setting. Delete
`~/.config/xfce4/xfconf/xfce-perchannel-xml/displays.xml` in the guest.

**Plasma is squeezed, or touches land in the wrong place.** A nested KWin 6.3.6 draws its own rotation
squeezed and does not turn touches, and at a scale like 1.5 reads touches in other units than it draws. Reset
it from a terminal in the desktop:

```
kscreen-doctor output.1.rotation.normal output.1.scale.2
```

Then turn or size the picture with [Zygone's menu](INPUT.md#zygones-menu), [`/data/local/zygone/bin/zygone
rotate`](USAGE.md#rotate) or [`/data/local/zygone/bin/zygone scale`](USAGE.md#scale).

**Text is blurred when zoomed in.** The desktop does not listen to Zygone's scale. Set Zoom back to 100 and use
the desktop's own scale, a whole one. Which ones listen: [`scale`](USAGE.md#scale).

**Plasma's own scale setting does nothing.** KWin from 6.4 on takes its scale from the screen it runs in. Use Zoom in
[Zygone's menu](INPUT.md#zygones-menu).

**A program goes fullscreen, and the desktop goes black.** KWin 6.3 and 6.4 hand Zygone a fullscreen client's
buffer as it is, even in a format Zygone does not offer, such as vkmark's XBGR16161616F. linux-dmabuf v4
says such a buffer ends the connection, so Zygone ends KWin's. KWin 6.5 fixed it. Debian 13 has KWin 6.3.6.

**Plasma's wallpaper stays cut after a turn and a change of scale.** KWin's own screenshot showed the same
cut, so it is the guest's, not Zygone's.

**Auto-rotate is off after Zygone ended badly.** Zygone holds Android's rotation while a desktop is shown,
and gives it back after. If the daemon was killed meanwhile, the next one gives it back when it starts, or switch
auto-rotate on in Android's quick settings.

## The GPU

**`DESKTOP_GPU` changes nothing.** As root in the container, `journalctl -t zygone-desktop` says `the CPU draws, not
DESKTOP_GPU=` and why: a typo, a file or a device that is missing, or one that the desktop's user may not open, who then
needs [one more group](DESKTOPS.md#a-desktop-that-is-not-root). If it says nothing, the container may still have
[the units of before](DESKTOPS.md#from-the-units-of-before), which do not read it.

**Programs under Plasma get half the frames, or Firefox shows old frames now and then.** Seen on an
Adreno with lfdevs' Mesa. `DESKTOP_GPU=turnip` sets the two variables that fix it: see
[Adreno](gpu/turnip/README.md#plasma-and-plasma-mobile).

**An X11 OpenGL program on an Adreno ends with `X error: 11`, or crashes.** `glxinfo` prints
`xcb_dri3_pixmap_from_buffer[s] failed` and `X error: 11`; `glxgears` crashes. lfdevs' kgsl driver marks its
pictures with a number only [Termux:X11](https://github.com/termux/termux-x11) knows, and Xwayland refuses them
([#142](https://github.com/lfdevs/mesa-for-android-container/issues/142)). Their release
[`r2` of 20261129](https://github.com/lfdevs/mesa-for-android-container/releases/tag/mesa-27.0.0-devel-20261129-r2) has a fix, so update the Mesa first. With an older one:
[X11 programs on an Adreno](gpu/turnip/README.md#xfce-and-other-x11-programs).

**Plasma on Zink has no animations.** KWin turns them off when it thinks it draws on the CPU:

- **Zink found no GPU.** Turnip on kgsl has no Vulkan device for the display node Zygone names, so KWin draws
  on `llvmpipe` (its support information says so). `MESA_VK_DEVICE_SELECT_FORCE_DEFAULT_DEVICE_DRI3=1` fixes
  it: see [Adreno](gpu/turnip/README.md#zink-instead).
- **Turnip did not load, on Arch.** lfdevs' Turnip needs `libdisplay-info.so.3`, and Arch has `.so.4`.
  Their release [`r2` of 20261129](https://github.com/lfdevs/mesa-for-android-container/releases/tag/mesa-27.0.0-devel-20261129-r2) should fix it
  ([#143](https://github.com/lfdevs/mesa-for-android-container/issues/143)).
- **KWin 6.8 and later asks EGL**, and lfdevs' Mesa before that `r2` gives every Zink display the software device, also on a
  GPU. The support information names the GPU and there are still no animations. The Mali Mesa fork's
  [`7dda980`](https://github.com/ravindu644/mesa-for-android-container/commit/7dda9804f08795913192dfd437631c93a0de01b9)
  has the same fix ([#144](https://github.com/lfdevs/mesa-for-android-container/issues/144)).

**Plasma on a Mali draws black, and its journal fills with `MESA: error: ZINK: vkCreateSemaphore failed
(VK_ERROR_INVALID_EXTERNAL_HANDLE)`.** From the guest's Zink on PanVK, seen on a Mali-G57 with the patched
kbase and vgem loaded. The cause is not known. vkcube straight on Zygone showed a real picture there.

## Touch and the mouse

**A finger held on XFCE's desktop opens no menu.** Plain touch has no mouse buttons. Switch to touchpad mode
(Zygone's menu, Input, Touchpad, or a four-finger tap) and tap with two fingers for the right button. See
[Touch, mouse and keyboard](INPUT.md#the-touchscreen-as-a-touchpad).

**A pinch does not zoom the whole screen.** Zygone has no magnifier. In touchpad mode it hands a pinch to the program
under the mouse, and Dolphin makes its icons larger with it. A magnifier is the desktop's own, as on any Linux computer.
To have everything larger, use Zoom in [Zygone's menu](INPUT.md#zygones-menu).

**A pinch does nothing in Firefox on XFCE.** Firefox on X11 hears it only with `MOZ_USE_XINPUT2=1`: see
[Inside XFCE](desktops/xfce/README.md#inside-xfce).

**The desktop's mouse speed setting does nothing.** A desktop inside Zygone cannot read the mouse itself.
Use Mouse speed in [Zygone's menu](INPUT.md#the-mouses-speed).

## Sound

**Plasma's volume applet says "No output or input devices found".** Sound plays anyway. "Show virtual devices"
in the applet's menu shows the phone. See [Sound](SOUND.md#plasmas-volume-applet-finds-no-device).

**No sound, and the desktop runs as root.** PulseAudio does not start by itself for root.
`zygone-desktop` starts it, and it needs [one file](sound/pulseaudio/README.md).

**YouTube in Firefox stops after about a minute with "Something went wrong. Refresh or try again later".**
Seen in a container whose timezone was UTC. With the phone's own timezone it played on.

## Network

**The container has no Wi-Fi during a takeover.** Wi-Fi goes down with Android's UI. The container needs host
networking and its own network program, for example NetworkManager: see
[what the container needs](TAKEOVER.md#what-the-container-needs). Droidspaces' `post_extract_fixes.sh` skips
NetworkManager, dhcpcd, resolved and networkd in a container with host networking. In the test that worked,
NetworkManager was installed after the container was made.

**Docker in a host-networking container fails with `iptables -N DOCKER`: "No chain/target/match by that
name".** Android's firewall rules name files the container does not have. During a takeover those rules are
emptied, and Docker 26.1.5 started.

**A NAT-mode container has no internet after Android's UI came back.** `net.ipv4.conf.<interface>.forwarding`
was 0 on every interface although `net.ipv4.ip_forward` read 1. Writing 0 and then 1 into `ip_forward` brings
it back. The cause is in [findings.md](../findings.md).

## The cable

**The laptop does not see the phone after replugging the cable during a takeover.** Use adb over Wi-Fi:
`adb tcpip 5555` before the takeover, and the guest joins the Wi-Fi.

**`adb` says "device not found" right after Android's UI came back.** Android sets up USB again when it
starts, and adb drops once. Try again a moment later.

## Report a bug

Make it happen again, and right after it paste this into a root shell on the phone (`su` in Termux, or `adb shell`
and then `su`). If the phone restarted by itself, paste it as soon as it is back.

```
D=/sdcard/zygone-report; Z=/data/local/zygone; rm -rf $D; mkdir -p $D
TAGS="zygone:V SurfaceFlinger:I GraphicBufferMapper:I SDM:I AndroidRuntime:E DEBUG:V *:S"
$Z/bin/zygone check > $D/check.txt 2>&1
$Z/bin/zygone status > $D/status.txt 2>&1
for f in $Z/log* $Z/boot.log $Z/boot.err; do [ -f $f ] && cp $f $D/; done
logcat -d -b main,system,crash $TAGS > $D/logcat.txt 2>&1
logcat -L -d $TAGS > $D/logcat-before-reboot.txt 2>&1
getprop | grep -E "boot.?reason|fingerprint|ro.board.platform|ro.hardware" > $D/props.txt
for f in $(grep -lE ">>> .*(surfaceflinger|zygone|app_process)" /data/tombstones/tombstone_?? 2>/dev/null); do cp $f $D/; done
for f in /sys/fs/pstore/console-ramoops*; do
  [ -f $f ] && sed -E "s/serialno=[^ ]*/serialno=removed/g; s/([0-9a-fA-F]{2}:){5}[0-9a-fA-F]{2}/MAC/g" $f > $D/${f##*/}.txt
done
tar -czf $D.tar.gz -C /sdcard zygone-report && rm -r $D && ls -l $D.tar.gz
```

It leaves one file on the phone, `zygone-report.tar.gz` in the internal storage. Serial numbers and MAC addresses are
taken out of the kernel's messages. Attach it to a
[bug report](https://github.com/ravindu644/zygone/issues/new/choose). Issues are public, so look through it first.

### The phone's graphics libraries

Only when we ask for them, for a phone that refuses the guest's memory. In a root shell:

```
D=/sdcard/zygone-gralloc; rm -rf $D; mkdir -p $D
for f in $(find /vendor/lib /vendor/lib64 /vendor/bin/hw /vendor/etc/vintf -type f 2>/dev/null | grep -iE "gralloc|mapper|allocator|graphicbuffer"); do
  mkdir -p $D${f%/*} && cp $f $D$f
done
getprop | grep -E "fingerprint|ro.board.platform|ro.hardware" > $D/props.txt
tar -czf $D.tar.gz -C /sdcard zygone-gralloc && rm -r $D && ls -l $D.tar.gz
```

They are the phone maker's files, so do not attach them to the issue. We say there where to send them.

---

Previous: [Command line reference](USAGE.md) | Next: [Devices](DEVICES.md)
