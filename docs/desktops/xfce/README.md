# XFCE

XFCE on Zygone's screen, through Xwayland. Give the container the screen first, as in
[Desktops](../../DESKTOPS.md#give-the-container-the-screen).

XFCE draws with X11, so [zygone-x.service](zygone-x.service) runs Xwayland as display `:1`, at the panel's
size. [zygone-xfce.service](zygone-xfce.service) needs it: the two start and stop together, and only XFCE has a
[path unit](zygone-xfce.path). [zygone-user](../zygone-user) runs both as root or as
[a user you name](../../DESKTOPS.md#a-desktop-that-is-not-root).

## Install

In the container, as root:

1. **Install the packages.** This is for Debian 13. On another distribution, install the same programs with its
   own package manager. The other steps stay the same.

   ```
   apt install xfce4 xwayland pulseaudio mesa-utils curl
   ```

2. **Add the service files.**

   ```
   cd /etc/systemd/system
   curl -fLO "https://raw.githubusercontent.com/ravindu644/zygone/main/docs/desktops/xfce/zygone-{x.service,xfce.service,xfce.path}"
   curl -fL -o /usr/local/bin/zygone-user https://raw.githubusercontent.com/ravindu644/zygone/main/docs/desktops/zygone-user
   chmod 755 /usr/local/bin/zygone-user
   ```

3. **Enable them at boot.**

   ```
   systemctl daemon-reload && systemctl enable --now zygone-xfce.path
   ```

4. **Set up the sound:** PulseAudio needs [one more file](../../sound/pulseaudio/README.md).
5. **Restart the container.** The desktop comes up with it.

## Inside XFCE

- **XFCE can keep a wrong size,** 1280x960, which Xwayland has for a moment at its start. Delete
  `~/.config/xfce4/xfconf/xfce-perchannel-xml/displays.xml`.
- **A held finger opens no menu.** Plain touch has no mouse buttons. In touchpad mode a two-finger tap is the
  right button. See [Touch, mouse and keyboard](../../INPUT.md#the-touchscreen-as-a-touchpad).

---

Back to [Desktops](../../DESKTOPS.md)
