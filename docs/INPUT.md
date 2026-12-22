# Touch, mouse and keyboard

All of this works with and without a [takeover](TAKEOVER.md). A desktop inside Zygone cannot read a mouse or a
keyboard itself, it only hears what Zygone tells it, so these settings are Zygone's, not the desktop's.

The touchscreen belongs to the desktop while it is shown, and Android gets no touches. A desktop made for
fingers, such as Plasma Mobile, needs nothing more. One made for a mouse wants [touchpad
mode](#the-touchscreen-as-a-touchpad).

## Zygone's menu

A thin bar sits on the screen's right edge. Tap it, or swipe in from it, for a card with a tab per setting:

| Tab | Does |
|---|---|
| Rotate | Turns the picture a quarter either way |
| Zoom | Shows it 25 percent smaller or larger, from 50 to 300 |
| Touch | Touchscreen or touchpad |
| Speed | The [mouse's speed](#the-mouses-speed), a quarter slower or faster |
| More | Keyboard, Use the camera area, Brightness, Android |

- **Keyboard** shows or hides [Zygone's own keyboard](#zygones-keyboard).
- **Use the camera area** gives the desktop the strip beside the camera too. Off by default.
- **Brightness** of the panel, on Android's own scale. During a takeover it lasts until Android comes back.
- **Android** goes back to Android, as Volume Down held for 5 seconds does.

Tap beside the card to close it. Hold the bar for half a second to drag it along the edge or to the other edge.
Choices are kept. The bar and card never pass touches to the desktop, so they work even when a desktop has
turned or scaled itself wrong. A touch that starts in the bar's 6 mm strip is the menu's.

The same settings have commands, and lines a guest can write into Zygone's control pipe: see the
[command line reference](USAGE.md#from-inside-the-guest).

## Zygone's keyboard

For a guest with no keyboard of its own. Menu, More, Keyboard. The desktop is made shorter to stay above it.

- The top strip is on every page: Esc, Tab, Ctrl, Alt, `|`, `-` and the arrows in vim's h j k l order.
- `?123` has digits and shell symbols, `1/2` the rest, `ABC` the letters. Fn has F1 to F12, Super, Insert,
  Delete, Print Screen, the Menu key, Home, End, Page Up and Page Down.
- Hold a page key and tap a symbol with another finger to type one symbol and come back.
- Shift, Ctrl, Alt and Super stay down for the next key: Ctrl, then C, is Ctrl+C. Tap twice to lock.
  Shift locked is Caps Lock, letters only.

Keys go through the US layout. It starts hidden on each visit.

## The touchscreen as a touchpad

Menu, Touch, Touchpad. Or tap with three fingers: that toggles for this visit only. An on-screen keyboard
wants plain touch.

| Fingers | What they do |
|---|---|
| One, moving | the mouse |
| One, tap | left click |
| Two, tap | right click |
| Two, moving | scroll |
| A tap, and a touch right after it | holds the left button to drag or select. Lifted at once: a double click |

A tap is under 200 ms and 2 mm. "Right after" is within 300 ms.

## The mouse's speed

Menu, Speed, then − or +: a step slower or faster, from 10 to 1000 percent, 150 by default. It sets a
plugged-in mouse and one finger in touchpad mode. A desktop's own mouse setting does nothing: it only hears
where the pointer is.

## A USB mouse or keyboard

Plug it in, before or while the desktop runs. Zygone takes it until the visit ends. The layout is US; the
desktop can set its own on top.

## The phone's own keys

| Key | Android's UI on | During a takeover |
|---|---|---|
| Volume Down | the desktop's volume down. Held for 5 seconds: Android's screen shows again, and the desktop waits for Zygone's [`show`](USAGE.md#show) command | the desktop's volume down. Held for 5 seconds: ends the visit, and Android comes back |
| Volume Up | the desktop's volume up | the desktop's volume up |
| Power | Android's own | turns the screen off and on |

How loud that is: see [Sound](SOUND.md#how-loud). Back on Android without a takeover, the desktop stays
connected and waits, drawing nothing, and the container's apps keep running.

Zygone does not take the touchscreen on a phone without a Volume Down key: there would be no way back.

---

Previous: [GPU](GPU.md) | Next: [Sound](SOUND.md)
