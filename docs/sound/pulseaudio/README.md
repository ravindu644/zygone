# PulseAudio

PulseAudio plays into Zygone's speaker pipe with one file, [zygone.pa](zygone.pa). It does not start by itself
for root, so the [desktops' units](../../DESKTOPS.md#pick-a-desktop) already start it in their
`ExecStartPre=` line.

## Install

In the container, as root:

1. **Install the packages.** This is for Debian 13. On another distribution, install the same programs with its
   own package manager.

   ```
   apt install pulseaudio pulseaudio-utils curl
   ```

2. **Add the file.**

   ```
   curl -fL --create-dirs -o /etc/pulse/default.pa.d/zygone.pa https://raw.githubusercontent.com/ravindu644/zygone/main/docs/sound/pulseaudio/zygone.pa
   ```

3. **Restart the desktop's service,** such as `systemctl restart zygone-plasma`, or the container.

## Test

`paplay` on any sound file plays from the phone. `pactl info` says `Default Sink: phone`.

---

Back to [Sound](../../SOUND.md)
