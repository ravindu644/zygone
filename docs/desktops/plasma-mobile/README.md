# Plasma Mobile

KDE's phone shell on Zygone's screen. Give the container the screen first, as in
[Desktops](../../DESKTOPS.md#give-the-container-the-screen).

## Install

In the container, as root:

1. **Install the packages.** This is for Debian 13. On another distribution, install the same programs with its
   own package manager. The other steps stay the same.

   ```
   apt install plasma-mobile maliit-keyboard pulseaudio mesa-utils curl
   ```

2. **Add the service files.**

   ```
   cd /etc/systemd/system
   curl -fLO "https://raw.githubusercontent.com/ravindu644/zygone/main/docs/desktops/plasma-mobile/zygone-plasma-mobile.{service,path}"
   curl -fL -o /usr/local/bin/zygone-user https://raw.githubusercontent.com/ravindu644/zygone/main/docs/desktops/zygone-user
   chmod 755 /usr/local/bin/zygone-user
   ```

   They are [zygone-plasma-mobile.service](zygone-plasma-mobile.service),
   [zygone-plasma-mobile.path](zygone-plasma-mobile.path) and [zygone-user](../zygone-user), which runs the
   desktop as root or as [a user you name](../../DESKTOPS.md#a-desktop-that-is-not-root).

3. **Enable them at boot.**

   ```
   systemctl daemon-reload && systemctl enable --now zygone-plasma-mobile.path
   ```

4. **Set up the sound:** PulseAudio needs [one more file](../../sound/pulseaudio/README.md).
5. **Restart the container.** The desktop comes up with it.

## Inside Plasma Mobile

- **Plasma's notes hold here too:** the scale, no rotation in the desktop, the mouse speed and the volume
  applet. See [Inside Plasma](../plasma/README.md#inside-plasma).
- **The on-screen keyboard opens for a finger, not the pointer.** With `maliit-keyboard` as KWin's keyboard
  (`InputMethod=/usr/share/applications/com.github.maliit.keyboard.desktop` and `VirtualKeyboardEnabled=true`
  under `[Wayland]` in `kwinrc`), a tap opens it, a click in touchpad mode does not. Tap with four fingers
  first.

---

Back to [Desktops](../../DESKTOPS.md)
