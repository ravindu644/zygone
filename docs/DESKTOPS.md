# Desktops

Put a desktop from a Droidspaces container on Zygone's screen, and make it start by itself. Zygone carries no
desktop and no patch for one: the setup is a bind mount and a desktop's unit files. Which desktop ran on which
phone is in [Devices](DEVICES.md).

## What the guest gets

Once the container [has the screen](#give-the-container-the-screen), it sees Zygone's Wayland socket at
`/run/zygone/wayland-0`, with the pipes `speaker` for [sound](SOUND.md) and `control` for
[settings](USAGE.md#from-inside-the-guest). A desktop on that socket gets:

- **One screen** with the phone's size, refresh rate and size in millimetres. On a phone with a camera notch it
  begins below the notch, unless "Use the camera area" is on in [Zygone's menu](INPUT.md#zygones-menu).
- **One window,** which fills the screen. A desktop is that window.
- **Whole scales** from 1 to 8, none in between.
- **Touch** from the start, plus a mouse and keyboard when plugged in. See
  [Touch, mouse and keyboard](INPUT.md).
- **CPU or GPU pictures.** `linux-dmabuf` buffers are shown without a copy where the phone allows it. See
  [GPU](GPU.md).

## The container

A [Droidspaces](https://github.com/ravindu644/Droidspaces-OSS) container that boots systemd. Debian 13 was
tested.

## Give the container the screen

Zygone keeps its socket and pipes in `/data/local/zygone/guest` on the phone. Bind it to `/run/zygone` in the
container, once, in the Droidspaces app:

1. **Open the container's menu:** tap its card while it is stopped, or press and hold it.
2. **Edit Container Configuration,** then **Bind Mounts**, under Advanced Options.
3. **Add Bind Mount.** **Folder on the phone:** `/data/local/zygone/guest`. **Path in the container:**
   `/run/zygone`. Leave the switches off, tap **Add**.
4. **Save Changes.** The bind comes with the container's next start.

On the command line it is `-B /data/local/zygone/guest:/run/zygone` on `start`, or
`bind_mounts=/data/local/zygone/guest:/run/zygone` in `container.config`.
[`/data/local/zygone/bin/zygone takeover -n NAME`](USAGE.md#takeover) adds it the same way. See Droidspaces'
[bind mounts](https://github.com/ravindu644/Droidspaces-OSS/blob/main/Documentation/Features.md#bind-mounts).

The folder is always there, so a restarted container gets the socket again. One desktop is shown at a time:
with the bind in several containers, the first desktop to connect keeps the screen until it is gone.

## Pick a desktop

Each folder holds a desktop's units and a README with what to install and how to turn it on.

| Desktop | Units |
|---------|-------|
| [Plasma](desktops/plasma/README.md) | `zygone-plasma.service` and `.path` |
| [Plasma Mobile](desktops/plasma-mobile/README.md) | `zygone-plasma-mobile.service` and `.path` |
| [XFCE](desktops/xfce/README.md), through Xwayland | `zygone-x.service`, `zygone-xfce.service` and `.path` |

Enable one only: two enabled desktops start together.

## The units

Each desktop has two units:

- **A service** runs the desktop. It is enabled for boot, so the desktop comes up with the container, in a
  [takeover](TAKEOVER.md) too.
- **A path unit** starts the service when Zygone's socket appears while the container already runs, for
  example after `stop` and `daemon` again.

A logout gives the phone back to Android, and the desktop stays down until the container restarts. After you
change a unit or add a [GPU](GPU.md) drop-in, run `systemctl daemon-reload` and restart the desktop's service.

## Switch desktops

As root in the container, here from Plasma to XFCE:

```
systemctl disable --now zygone-plasma.path
systemctl daemon-reload && systemctl enable --now zygone-xfce.path
```

---

Previous: [Getting started](INSTALL.md) | Next: [GPU](GPU.md)
