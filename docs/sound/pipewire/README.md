# PipeWire

PipeWire plays into Zygone's speaker pipe with [zygone.conf](zygone.conf). The desktops' units start
PulseAudio, so a drop-in, [pipewire-unit.conf](pipewire-unit.conf), makes the desktop's service start PipeWire
instead. Only one sound server may write into the pipe.

## Install

In the container, as root:

1. **Install the packages.** This is for Debian 13. On another distribution, install the same programs with its
   own package manager.

   ```
   apt install pipewire pipewire-bin wireplumber pipewire-pulse curl
   ```

2. **Add the pipe.**

   ```
   curl -fL --create-dirs -o /etc/pipewire/pipewire.conf.d/zygone.conf https://raw.githubusercontent.com/ravindu644/zygone/main/docs/sound/pipewire/zygone.conf
   ```

3. **Add the drop-in.** Run the lines for your desktop:

   ```
   # Plasma
   curl -fL --create-dirs -o /etc/systemd/system/zygone-plasma.service.d/pipewire.conf https://raw.githubusercontent.com/ravindu644/zygone/main/docs/sound/pipewire/pipewire-unit.conf
   systemctl daemon-reload && systemctl restart zygone-plasma

   # Plasma Mobile
   curl -fL --create-dirs -o /etc/systemd/system/zygone-plasma-mobile.service.d/pipewire.conf https://raw.githubusercontent.com/ravindu644/zygone/main/docs/sound/pipewire/pipewire-unit.conf
   systemctl daemon-reload && systemctl restart zygone-plasma-mobile

   # XFCE
   curl -fL --create-dirs -o /etc/systemd/system/zygone-xfce.service.d/pipewire.conf https://raw.githubusercontent.com/ravindu644/zygone/main/docs/sound/pipewire/pipewire-unit.conf
   systemctl daemon-reload && systemctl restart zygone-xfce
   ```

## Test

`pw-play` on any sound file plays from the phone. `pactl info` says `PulseAudio (on PipeWire ...)` and
`Default Sink: phone`.

---

Back to [Sound](../../SOUND.md)
