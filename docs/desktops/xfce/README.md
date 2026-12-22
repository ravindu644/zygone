# XFCE

XFCE on Zygone's screen, through Xwayland. Give the container the screen first, as in
[Desktops](../../DESKTOPS.md#give-the-container-the-screen).

XFCE draws with X11, so [zygone-x.service](zygone-x.service) runs Xwayland as display `:1`, at the panel's
size. [zygone-xfce.service](zygone-xfce.service) is bound to it: the two start and stop together, and only
XFCE has a [path unit](zygone-xfce.path).

> [!WARNING]
> Leave **Configure Termux:X11** off. With it on, Droidspaces sets `DISPLAY=:5` in every login shell, and the
> XFCE images' `xfce-autostart.service` starts a second XFCE there at boot
> ([Droidspaces' guide](https://github.com/ravindu644/Droidspaces-OSS/blob/main/Documentation/Graphics-and-Audio.md#a-desktop-that-starts-at-boot)).

## Install

In the container, as root:

```
apt install xfce4 xwayland pulseaudio mesa-utils curl
cd /etc/systemd/system
curl -fLO "https://raw.githubusercontent.com/ravindu644/zygone/main/docs/desktops/xfce/zygone-{x.service,xfce.service,xfce.path}"
systemctl daemon-reload && systemctl enable --now zygone-xfce.path
```

PulseAudio needs [one more file](../../sound/pulseaudio/README.md).

## Inside XFCE

- **XFCE can keep a wrong size,** 1280x960, which Xwayland has for a moment at its start. Delete
  `~/.config/xfce4/xfconf/xfce-perchannel-xml/displays.xml`.
- **A held finger opens no menu.** Plain touch has no mouse buttons. In touchpad mode a two-finger tap is the
  right button. See [Touch, mouse and keyboard](../../INPUT.md#the-touchscreen-as-a-touchpad).

---

Back to [Desktops](../../DESKTOPS.md)
