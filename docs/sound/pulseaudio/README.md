# PulseAudio

PulseAudio plays into Zygone's speaker pipe with one file, [zygone.pa](zygone.pa). It does not start by itself
for root, so the [desktops' units](../../DESKTOPS.md#pick-a-desktop) already start it in their
`ExecStartPre=` line.

## Install

In the container, as root:

```
apt install pulseaudio pulseaudio-utils curl
curl -fL --create-dirs -o /etc/pulse/default.pa.d/zygone.pa https://raw.githubusercontent.com/ravindu644/zygone/main/docs/sound/pulseaudio/zygone.pa
```

Then restart the desktop's service, such as `systemctl restart zygone-plasma`, or the container.

## Test

`paplay` on any sound file plays from the phone. `pactl info` says `Default Sink: phone`.

---

Back to [Sound](../../SOUND.md)
