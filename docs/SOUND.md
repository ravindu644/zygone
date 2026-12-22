# Sound

Speaker only, no microphone. Works with and without a [takeover](TAKEOVER.md).

`/run/zygone/speaker` in the guest is a pipe, in the folder the container gets with its
[bind mount](DESKTOPS.md#give-the-container-the-screen). What is written into it comes out of the phone:
48000 Hz, stereo, signed 16 bit, little endian. Any guest with the folder may play, also while another one's
desktop is shown.

PulseAudio or PipeWire plays into it. Use whichever your desktop already has:
`ps -e | grep -E 'pulseaudio|pipewire'` tells which runs.

| Sound server | Setup |
|---|---|
| [PulseAudio](sound/pulseaudio/README.md) | One file. The desktops' units already start it. |
| [PipeWire](sound/pipewire/README.md) | One file, and a drop-in that starts it in place of PulseAudio. |

> [!WARNING]
> While the desktop is shown, Android's media volume is held at its top, so the desktop's 100 % is as loud as
> the phone goes. Turn the desktop's volume down before the first test.

## How loud

While the desktop is shown its volume is the only one: Android's media volume is held at its top, and the
volume keys change the desktop's volume. Android's volume comes back as it was when Android's screen does. Only
a crash of Zygone's screen process leaves it at the top, until a volume key press or the end of the next visit.

- Headphones keep Android's volume as well, because of its hearing limit.
- Going past 100 % in the desktop, such as Plasma's "Raise maximum volume", can make it crackle.
- Without `/dev/uinput` the volume keys stay Android's when Android's UI is on, and the two volumes stack.

## Plasma's volume applet finds no device

It says "No output or input devices found" because it hides virtual devices. "Show virtual devices" in its
menu brings the phone back. Sound plays either way.

Phones it was heard on are in [Devices](DEVICES.md).

---

Previous: [Touch, mouse and keyboard](INPUT.md) | Next: [Takeover](TAKEOVER.md)
