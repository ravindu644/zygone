# Touch, mouse and keyboard

All of this works with and without a [takeover](TAKEOVER.md). A desktop inside Zygone cannot read a mouse or a
keyboard itself, it only hears what Zygone tells it, so these settings are Zygone's, not the desktop's.

The touchscreen belongs to the desktop while it is shown, and Android gets no touches. A desktop made for
fingers, such as Plasma Mobile, needs nothing more. One made for a mouse wants [touchpad
mode](#the-touchscreen-as-a-touchpad).

## Zygone's menu

A thin bar sits on the screen's right edge. Tap it or swipe in from it, and the menu is there, over the whole screen. A
plugged-in mouse or touchpad clicks both, with a cursor of Zygone's own over the menu. The mouse that the touchscreen
moves in [touchpad mode](#the-touchscreen-as-a-touchpad) passes behind them, and so does a pen's: a tap opens them.

| Tab | Has |
|---|---|
| Screen | Move to monitor, Zoom, Brightness, Refresh rate, Use the camera area |
| Rotation | Rotate, Auto-rotate, Allowed directions |
| Input | Keyboard, Touch, [Mouse speed](#the-mouses-speed) |
| Android | Back to Android |
| More | About: Zygone's version |

Where there is a bar between − and +, tap it anywhere to go right to that value.

**Zoom, brightness, rotation and the camera area are seen on the desktop.** So when one of them changes, the rest of the
menu steps aside and only its own row stays, over your desktop. Keep tapping until it looks right, then tap the desktop to
go back to the menu, or ✕ to close it. Tap such a setting's name for the same look without changing anything.

- **Move to monitor** sends the desktop to one that is plugged in, as [`zygone show monitor`](USAGE.md#show) does. It is
  there only while one is, and on the monitor it is **Move to phone**.
- **Zoom** shows the desktop smaller or larger, from 50 to 300 percent.
- **Brightness** of the panel, on Android's own scale. During a takeover it lasts until Android comes back.
- **Refresh rate** steps through the rates the panel has. Only in a [takeover](TAKEOVER.md#the-refresh-rate), on
  Android 12 and later, and not on a panel with one rate.
- **Use the camera area** gives the desktop the strip beside the camera too. Off by default, and not there on a phone
  without one.
- **Rotate** turns the picture a quarter either way, or to the next direction that is allowed.
- **Auto-rotate** turns the picture with the phone. Off by default, and turning it by hand switches it off. See
  [auto-rotate](USAGE.md#auto-rotate).
- **Allowed directions** are the four that Rotate and auto-rotate go through. Tap one to leave it out, or back in. The
  last one stays. See [`orientations`](USAGE.md#orientations).
- **Keyboard** shows or hides [Zygone's own keyboard](#zygones-keyboard).
- **Touch** makes the touchscreen a [touchpad](#the-touchscreen-as-a-touchpad), or a touchscreen again.
- **Back to Android** does what Volume Down held for 5 seconds does. Zygone's
  [companion app](INSTALL.md#the-app) brings the desktop back. In a takeover it ends that.

A tap beside everything goes one step back, and ✕ closes the menu. Hold the bar for half a second to drag it along the
edge or to the other edge. Choices are kept. The bar and the menu never pass touches to the desktop, so they work even
when a desktop has turned or scaled itself wrong. A touch that starts in the bar's 6 mm strip is the menu's.

The same settings have commands, and lines a guest can write into Zygone's control pipe: see the
[command line reference](USAGE.md#from-inside-the-guest).

## Zygone's keyboard

For a guest with no keyboard of its own. Menu, Input, Keyboard, Docked. The desktop is made shorter to stay above it.

- The top strip is on every page: Esc, Tab, Ctrl, Alt, `|`, `-` and the arrows in vim's h j k l order.
- `?123` has digits and shell symbols, `1/2` the rest, `ABC` the letters. Fn has F1 to F12, Super, Insert,
  Delete, Print Screen, the Menu key, Home, End, Page Up and Page Down.
- Hold a page key and tap a symbol with another finger to type one symbol and come back.
- Shift, Ctrl, Alt and Super stay down for the next key: Ctrl, then C, is Ctrl+C. Tap twice to lock.
  Shift locked is Caps Lock, letters only.

Keys go through the US layout. It starts hidden on each visit.

## The touchscreen as a touchpad

Menu, Input, Touchpad. Or tap with four fingers: that toggles for this visit only. An on-screen keyboard
wants plain touch.

The gestures are those of a Linux laptop, with libinput's defaults, but a page follows the fingers that scroll it:

| Fingers | What they do |
|---|---|
| One, moving | the mouse |
| One, tap | left click |
| Two, tap | right click |
| Three, tap | middle click, which pastes in many programs |
| Any of these taps, and one finger right after it | holds that button to drag. After a one-finger tap, lifted at once: a double click |
| Two, moving | scroll |
| Two, apart, together or turning | pinch, or turn |
| Three or four, moving | swipe, or pinch |
| Four, tap | plain touch, and back |

A tap is under 180 ms and 1.3 mm, and the one with four fingers under 300 ms in all. "Right after" is within 180 to
220 ms. The mouse moves once a touch is no tap any more, so not for its first 1.3 mm. A drag that reaches the edge of
the glass goes on if the finger comes back within 300 ms.

Swipes and pinches are the desktop's to use. Sway does nothing with them until its config says so:

```
bindgesture swipe:right workspace prev
bindgesture swipe:left workspace next
```

**Resizing a window in Sway** is Super and a drag with the right button: tap Super on [Zygone's
keyboard](#zygones-keyboard) (Fn page), tap the window with two fingers, and at once drag with one. Tap Super again
twice to let it go, or press any key.

## A real touchpad

One in a keyboard cover, or on USB or Bluetooth, has the gestures above but the tap with four fingers, whether the
touchscreen is a touchpad or not. Zygone takes it until the visit ends, as it does a mouse.

Its buttons work too. On a clickpad, which is pressed down anywhere, the fingers on it say which button: one is left,
two are right, three are middle. Hold it down to drag, with another finger if you like.

## A pen

A pen made for the phone's own screen is a mouse that is where its tip is. Over the glass it moves the mouse, its
tip is the left button, as is an eraser, and its side buttons are right and middle. It works on Zygone's menu and
keyboard too. A desktop hears nothing of how hard it presses or how it is tilted.

While the pen is at the glass, fingers and the hand that holds it do nothing.

## The mouse's speed

Menu, Input, Mouse speed: from 25 to 1000 percent, 150 by default, and down to 10 with [`zygone mouse`](USAGE.md#mouse). It sets a
plugged-in mouse and one finger on a touchpad of either kind. A desktop's own mouse setting does nothing: it only hears
where the pointer is.

## A USB mouse or keyboard

Plug it in, before or while the desktop runs. Zygone takes it until the visit ends. The layout is US; the
desktop can set its own on top. A mouse whose worn button counts one click as two is put right.

## On a monitor

With the desktop [on a monitor](USAGE.md#show) the touchscreen and the volume keys stay Android's, and the desktop
gets what is plugged in: a mouse, a keyboard, through a hub if the phone has one port. Bluetooth ones too: Zygone
takes every mouse and keyboard that Linux shows it, so Android has none of them until the desktop is hidden. [Zygone's
menu](#zygones-menu) leaves out what is the phone's there: Brightness, Refresh rate, the camera area, Auto-rotate,
Allowed directions and Touch. With no keyboard to
plug in, a mouse types on Zygone's. Volume Down held for 5 seconds hides the desktop there too.

## The phone's own keys

| Key | Android's UI on | During a takeover |
|---|---|---|
| Volume Down | the desktop's volume down. Held for 5 seconds: Android's screen shows again, and the desktop waits for Zygone's [companion app](INSTALL.md#the-app) | the desktop's volume down. Held for 5 seconds: ends the visit, and Android comes back |
| Volume Up | the desktop's volume up | the desktop's volume up |
| Power | the phone sleeps with Android locked, and [the desktop can lock itself](#locking-the-desktop). Again: the phone wakes, on the desktop | turns the screen off and on |

How loud that is: see [Sound](SOUND.md#how-loud). Back on Android without a takeover, the desktop stays
connected and waits, drawing nothing, and the container's apps keep running.

While the desktop is shown without a takeover, what Android does with Power held or pressed twice, such as its power
menu, the camera or Emergency SOS, does not work. Go [back to Android](#zygones-menu) for those.

Zygone does not take the touchscreen on a phone without a Volume Down key: there would be no way back.

### Locking the desktop

As it turns the screen off, Power taps the lock key that some keyboards have, `XF86ScreenSaver`, for the desktop, in a
takeover too. It needs two things:

1. **[A desktop that is not root](DESKTOPS.md#a-desktop-that-is-not-root).** As root it hears nothing of Power: some lock
   screens, Plasma's on Ubuntu 26.04 among them, never let root back in.
2. **A password for that user,** with `passwd NAME` in the container. The lock screen asks for it.

What the key does is the desktop's to say:

- **Plasma** locks itself, with nothing to set up.
- **XFCE** does nothing until it is told to. In the desktop, with a locker such as `xfce4-screensaver` installed:

  ```
  xfconf-query -c xfce4-keyboard-shortcuts -p /commands/custom/XF86ScreenSaver -n -t string -s xflock4
  ```

- **Sway** the same, in its config: `bindcode 160 exec swaylock -f`. By its name Sway takes the key for another one.

---

Previous: [GPU](GPU.md) | Next: [Sound](SOUND.md)
