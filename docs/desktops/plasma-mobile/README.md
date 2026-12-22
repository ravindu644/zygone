# Plasma Mobile

KDE's phone shell on Zygone's screen. Give the container the screen first, as in
[Desktops](../../DESKTOPS.md#give-the-container-the-screen).

## Install

In the container, as root:

```
apt install plasma-mobile maliit-keyboard pulseaudio mesa-utils curl
cd /etc/systemd/system
curl -fLO "https://raw.githubusercontent.com/ravindu644/zygone/main/docs/desktops/plasma-mobile/zygone-plasma-mobile.{service,path}"
systemctl daemon-reload && systemctl enable --now zygone-plasma-mobile.path
```

The files are [zygone-plasma-mobile.service](zygone-plasma-mobile.service) and
[zygone-plasma-mobile.path](zygone-plasma-mobile.path).
PulseAudio needs [one more file](../../sound/pulseaudio/README.md).

## Inside Plasma Mobile

- **Plasma's notes hold here too:** a whole scale, no rotation in the desktop, the mouse speed and the volume
  applet. See [Inside Plasma](../plasma/README.md#inside-plasma).
- **The on-screen keyboard opens for a finger, not the pointer.** With `maliit-keyboard` as KWin's keyboard
  (`InputMethod=/usr/share/applications/com.github.maliit.keyboard.desktop` and `VirtualKeyboardEnabled=true`
  under `[Wayland]` in `kwinrc`), a tap opens it, a click in touchpad mode does not. Tap with three fingers
  first.

---

Back to [Desktops](../../DESKTOPS.md)
