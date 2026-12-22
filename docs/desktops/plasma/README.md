# Plasma

KDE Plasma on Zygone's screen. Give the container the screen first, as in
[Desktops](../../DESKTOPS.md#give-the-container-the-screen).

## Install

In the container, as root:

```
apt install plasma-desktop kwin-wayland pulseaudio mesa-utils curl
cd /etc/systemd/system
curl -fLO "https://raw.githubusercontent.com/ravindu644/zygone/main/docs/desktops/plasma/zygone-plasma.{service,path}"
systemctl daemon-reload && systemctl enable --now zygone-plasma.path
```

The files are [zygone-plasma.service](zygone-plasma.service) and [zygone-plasma.path](zygone-plasma.path).
PulseAudio needs [one more file](../../sound/pulseaudio/README.md).

## Inside Plasma

- **Use a whole scale.** At 1.5 a nested KWin 6.3.6 reads touches in other units than it draws. For other
  sizes use Zoom in [Zygone's menu](../../INPUT.md#zygones-menu): Plasma at 200 % with Zoom at 75 looks like
  150 %.
- **Do not rotate in the desktop.** A nested KWin 6.3.6 draws its own rotation squeezed and does not turn
  touches. Use Rotate in [Zygone's menu](../../INPUT.md#zygones-menu)
  instead.
- **Mouse speed** is Speed in Zygone's menu, not Plasma's settings. See
  [Touch, mouse and keyboard](../../INPUT.md#the-mouses-speed).
- **The volume applet** may find no devices while sound plays. See
  [Sound](../../SOUND.md#plasmas-volume-applet-finds-no-device).

---

Back to [Desktops](../../DESKTOPS.md)
