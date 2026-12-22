# When the guest turns or scales its own display

Researched on 19 December 2026 on the Galaxy S10 5G, Debian 13's KWin 6.3.6 nested on Zygone.
The trace is in [guest-rotation/trace-excerpt.txt](guest-rotation/trace-excerpt.txt). Upstream
clones read for this page are not in the repository: KWin v6.3.6 and master ([`30b050e`](https://invent.kde.org/plasma/kwin/-/commit/30b050e9625cbf073f8d97549da6cf32350ed5ac)), wlroots
([`48ccfd6`](https://gitlab.freedesktop.org/wlroots/wlroots/-/commit/48ccfd64dadac33009601ab8442b99567acb3f8a)), Weston ([`13ee732`](https://gitlab.freedesktop.org/wayland/weston/-/commit/13ee7328333af1300335eaa56946f021325185e3)), Mutter ([`4187592`](https://gitlab.gnome.org/GNOME/mutter/-/commit/41875922dabba1b03afd2edf3a5b5da8ad02ef9a)), Termux:X11, Anland, xserver.

> [!TIP]
> **Short version.** KDE's own rotation cannot work while KWin 6.3.6 runs nested, whatever the host
> does. KWin draws the turned desktop unturned into its usual buffer, measures its damage on itself
> turned, and adds touch without turning it. Nothing in what it sends changes when it turns, so a host
> cannot even see it. Zygone draws all of a picture whose damage is measured on something else, which
> ends the half-old screen; KWin's touch stays wrong when it is turned or at a scale like 1.5.
> Turning and sizing the screen is Zygone's job:
> `zygone rotate`, or a line in `/run/zygone/control`.

## What KWin sends when it turns or scales

Seen in Zygone's own log (`WAYLAND_DEBUG=server`), with `kscreen-doctor` doing what the Display page does:

| KDE setting | Buffer | `set_buffer_scale` | `set_buffer_transform` | Damage on the 540x1070 window |
|---|---|---|---|---|
| normal, 200 % | 1080x2140 | 2 | never | inside it, for example `0,1010 540x60` |
| 90 degrees, 200 % | 1080x2140 | 2 | never | `0,0 1070x540`: turned |
| normal, 150 % | 1080x2140 | 2 | never | `0,0 720x1427` and `0,1365 720x62`: at 150 % |

Zygone clipped that damage to the window and drew only that part. The rest of the panel kept the
picture before: half the screen old, half stretched.

## Why, in KWin's source

- `WaylandOutput::present()` sends attach, `damage(frame->damage())` and `setScale(ceil(scale()))`,
  nothing else (`src/backends/wayland/wayland_output.cpp`, v6.3.6).
- The swapchain has `modeSize()`, the unturned size (`wayland_egl_backend.cpp`). The scene is laid
  out for the turned size. Only the drm backend gives the render target a transform.
- Touch is `output->geometry().topLeft() + tp->position()`, not turned and not scaled
  (`wayland_backend.cpp`).
- Fixed upstream in [`af3c440f`](https://invent.kde.org/plasma/kwin/-/commit/af3c440ff7f0a52d8c690d44426a9653e379752f) (21 September 2026), "backends/wayland: turn everything with the
  display": "rotating a nested output produces garbage... and puts the pointer next to where it is
  drawn". In no release tag when read. Touch is still not turned on master.
- No protocol lets a host forbid a nested KWin to turn: its output capabilities have no rotation bit,
  and the 6.3.6 backend binds neither `wl_output` nor `xdg_output` from its host.

## What others do

| Project | A guest that turns or resizes |
|---|---|
| Termux:X11 | Offers only `RR_Rotate_0` (`lorieRRGetInfo`), so `xrandr --rotate` is refused. One mode, forced back to the app's size at the next Android layout. Its maintainer: "Rotating only output surface and touchscreen orientation is not an option" (issue 748). |
| Xwayland | Says yes and ignores it: the rotation argument is unused, a mode is emulated per client. |
| XServer XSDL, Xvnc | Only rotation 0. |
| Anland (a KWin backend) | Lets KScreen turn; touch goes through the inverse transform, the picture stays the phone's size. |
| wlroots, Weston nested | Draw the turn into the buffer themselves; Weston forces NORMAL for fullscreen outputs. |

Nobody watches the guest and turns it back. The X servers refuse up front; the Wayland hosts never see it.

## What Zygone does

- A surface whose damage once reached past its edge without covering all of it is drawn whole from
  then on (`apply()` in `src/server/surface.c`, test "damage that reaches outside the window").
  Damage of "everything" sent as `INT32_MAX` does not count.
- Turning is Zygone's: `zygone rotate` on the phone, `rotate 90` in `/run/zygone/control` in the guest.
- Not done: reaching into the guest to turn KWin back. That would put a desktop's setting into Zygone.
