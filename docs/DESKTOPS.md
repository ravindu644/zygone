# Desktops

Put a desktop from a Droidspaces container on Zygone's screen, and make it start by itself. Zygone carries no
desktop and no patch for one: the setup is a switch in Droidspaces and a desktop's unit files. Which desktop ran
on which phone is in [Devices](DEVICES.md).

## What the guest gets

Once the container [has the screen](#give-the-container-the-screen), it sees Zygone's Wayland socket at
`/run/zygone/wayland-0`, with the pipes `speaker` for [sound](SOUND.md) and `control` for
[settings](USAGE.md#from-inside-the-guest). A desktop on that socket gets:

- **One screen** with the phone's size, refresh rate and size in millimetres. On a phone with a camera notch it
  begins below the notch, unless "Use the camera area" is on in [Zygone's menu](INPUT.md#zygones-menu).
- **One window,** which fills the screen. A desktop is that window.
- **A scale.** Its own, in whole numbers from 1 to 8, or [Zygone's](USAGE.md#scale), which newer desktops draw
  sharp at any percentage.
- **Touch** from the start, plus a mouse and keyboard when plugged in. See
  [Touch, mouse and keyboard](INPUT.md).
- **CPU or GPU pictures.** `linux-dmabuf` buffers are shown without a copy where the phone allows it. See
  [GPU](GPU.md).

## The container

Any [Droidspaces](https://github.com/ravindu644/Droidspaces-OSS) container that boots systemd.

## Give the container the screen

Once, in the Droidspaces app:

1. **Open the container's menu:** tap its card while it is stopped, or press and hold it.
2. **Edit Container Configuration,** then turn on **Zygone Display**. When it cannot be turned on, the line under
   it says why: Zygone's daemon has to run, and one container at a time can have it.
3. **Save Changes.** The container has the screen from its next start.

### The bind mount by hand

For a Droidspaces without the switch. In **Edit Container Configuration**:

1. **Bind Mounts**, under Advanced Options.
2. **Add Bind Mount.** **Folder on the phone:** `/data/local/zygone/guest`. **Path in the container:**
   `/run/zygone`. Leave the switches off, tap **Add**.
3. **Save Changes.** The bind comes with the container's next start.

Several containers can have the bind, but one desktop is shown at a time: the first to connect keeps the screen
until it is gone.

## Pick a desktop

Each folder holds a desktop's units and a README with what to install and how to turn it on.

| Desktop | Units |
|---------|-------|
| [Plasma](desktops/plasma/README.md) | `zygone-plasma.service` and `.path` |
| [Plasma Mobile](desktops/plasma-mobile/README.md) | `zygone-plasma-mobile.service` and `.path` |
| [XFCE](desktops/xfce/README.md), through Xwayland | `zygone-x.service`, `zygone-xfce.service` and `.path` |

Enable one only: they stop each other, and of two that are enabled systemd starts one.

## The units

Each desktop has two units:

- **A service** runs the desktop. It is enabled for boot, so the desktop comes up with the container, in a
  [takeover](TAKEOVER.md) too.
- **A path unit** starts the service when Zygone's socket appears while the container already runs, for
  example after `stop` and `daemon` again.

When a desktop ends:

- **A logout** gives the phone back to Android, and the desktop stays down until the container restarts.
- **A crash** starts it again. If it crashes at every start, systemd
  [gives up](TROUBLESHOOTING.md#the-screen).
- **Plasma and Plasma Mobile** restart a crashed KWin themselves, but the screen
  [stays black](TROUBLESHOOTING.md#the-screen). A session that ends by itself counts as a logout.

After you change a unit or add a [GPU](GPU.md) drop-in, run `systemctl daemon-reload` and restart the desktop's
service.

## A desktop that is not root

The desktops run as root. For another user:

1. **Create the user.** In the container, as root:

   ```
   useradd -m -s /bin/bash -G aid_inet,aid_net_raw NAME
   usermod -aG droidspaces-gpu NAME      # only for Turnip
   ```

   Many kernels up to 4.14 give a user no network without the two `aid_` groups. Every container installed by the
   Droidspaces app has them.
2. **Name the user.** In the Droidspaces app, **Edit Container Configuration**, then **Environment Variables**,
   under Advanced Options. Add the line `DESKTOP_USER=NAME`, and **Save Changes**.
3. **Restart the container.**

The desktop, its sound server and Xwayland then run as that user. On XFCE, root's X11 programs are refused from then
on: Xwayland lets in only the user it runs as.

---

Previous: [Getting started](INSTALL.md) | Next: [GPU](GPU.md)
