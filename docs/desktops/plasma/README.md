# Plasma

KDE Plasma on Zygone's screen. Give the container the screen first, as in
[Desktops](../../DESKTOPS.md#give-the-container-the-screen).

## Install

In the container, as root:

1. **Install the packages.** This is for Debian 13. On another distribution, install the same programs with its
   own package manager. The other steps stay the same.

   ```
   apt install plasma-desktop kwin-wayland pulseaudio mesa-utils curl
   ```

2. **Add the service files.**

   ```
   cd /etc/systemd/system
   curl -fLO "https://raw.githubusercontent.com/ravindu644/zygone/main/docs/desktops/plasma/zygone-plasma.{service,path}"
   curl -fL -o /usr/local/bin/zygone-user https://raw.githubusercontent.com/ravindu644/zygone/main/docs/desktops/zygone-user
   chmod 755 /usr/local/bin/zygone-user
   ```

   They are [zygone-plasma.service](zygone-plasma.service), [zygone-plasma.path](zygone-plasma.path) and
   [zygone-user](../zygone-user), which runs the desktop as root or as
   [a user you name](../../DESKTOPS.md#a-desktop-that-is-not-root).

3. **Enable them at boot.**

   ```
   systemctl daemon-reload && systemctl enable --now zygone-plasma.path
   ```

4. **Set up the sound:** PulseAudio needs [one more file](../../sound/pulseaudio/README.md).
5. **Restart the container.** The desktop comes up with it.

## Inside Plasma

- **Scale, with KWin 6.4 and later:** use Zoom in [Zygone's menu](../../INPUT.md#zygones-menu), any step is sharp.
  Plasma's own scale setting does nothing there.
- **Scale, with KWin 6.3 (Debian 13):** use Plasma's own, a whole one. At 1.5 a nested KWin 6.3.6 reads touches in
  other units than it draws. For other sizes add Zoom: Plasma at 200 % with Zoom at 75 looks like 150 %.
- **Do not rotate in the desktop.** A nested KWin 6.3.6 draws its own rotation squeezed and does not turn
  touches. Use Rotate in [Zygone's menu](../../INPUT.md#zygones-menu)
  instead.
- **Mouse speed** is Speed in Zygone's menu, not Plasma's settings. See
  [Touch, mouse and keyboard](../../INPUT.md#the-mouses-speed).
- **The volume applet** may find no devices while sound plays. See
  [Sound](../../SOUND.md#plasmas-volume-applet-finds-no-device).

---

Back to [Desktops](../../DESKTOPS.md)
