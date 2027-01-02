# The menu

> [!NOTE]
> Designed with Ravindu on a canvas, and approved on 2 January 2027. It replaces the page with five tabs of December
> 2026, whose last tab had grown into a list that people scrolled: that spec is in this file's history. The canvas:
> https://claude.ai/artifact/64dUtj9vb4oPoCdQ2BNNsG

A page over all of the glass, for a thumb. Tap the handle on the glass's edge and it is there, at once: nothing in
it moves, fades or scrolls. Five tabs hold one kind of thing each, a name over its control, and the names keep their
height from tab to tab. What a setting does to the desktop has to be seen, and a page covers it, so while one of those
is changed all but its own row [steps aside](#4-stepping-aside).

`menu_page()` in `menu_page.c` turns what there is (the glass, the tab, the values, a monitor or none) into one list
of rectangles. `menu.c` draws that list and looks a finger up in it, and the tests tap it: there is no second place
that knows where a thing is. **A new setting is a line in the table there, and its value in `value_of()` and `act()` in
`menu.c`.**

## 1. Units

```
u = min(short_side / 360, long_side / 780)        of the glass, in its own pixels
```

- A turned glass keeps the u it has upright, so a key is as large under a finger at every turn.
- The page is laid out and drawn in the glass's pixels, whatever the zoom: it neither grows with it nor blurs.
- Sizes are in u, colours sRGB and an alpha, kept premultiplied.

## 2. Colours and type

| Name | Colour | For |
|---|---|---|
| ground | #000000 | the page, opaque |
| ink | #f2f2f2 | names, values, glyphs, what is chosen or on |
| label | #a8a8a8 | explanations, the choice not taken |
| key | #262626 | round keys, buttons, a pill's ground, a switch that is off |
| held | #3a3a3a | a key under a finger, a bar's empty segments |
| bar | #111111 | under the tabs, a setting on its own, a note |
| hairline | ink at 0.12 | over each row, and round what is #111111 |

What cannot be done now has 0.35 of its alpha. All text is the splash's Cantarell. Titles are 30u from letters
of their own size (`cantarell.h` has them at 96 pixels beside the 48 of the rest: a title is about 90 tall on a
1080p phone), names and buttons 15u, values 20u standing up and 16u lying down, explanations and choices 13u.

## 3. The page

Standing up, from the top of what the camera leaves:

| Part | Where |
|---|---|
| Title | 20u from the left, 16u down, 44u tall |
| ✕ | at its height on the right, a 44u square with 14u corners. Not a circle: the circles are − and + |
| Rows | from 56u below the title's top, 20u from both sides, a hairline over each |
| Tabs | a bar 64u tall and 8u from the sides, 12u from the bottom, 22u corners. The open one is ink with black on it |

| Row | Tall | Is |
|---|---|---|
| steps | 104u | name left, value right, under them −, a bar of segments, + |
| choices | 104u | name, under it a pill as wide as the row, in halves |
| switch | 60u | name, a 44 by 26u switch. The whole row is the key |
| directions | 130u | name, four tiles of 76u: a phone that way up, its degrees, a tick or an empty ring |
| Move | 60u | one button as wide as the row |
| Back to Android | 112u | two lines that say what it does, and the button under them |
| About | 132u | the penguin, Zygone's name as the splash has it, the version and the commit, the repository |

**Lying down** the same rows have their names in a column on the left and their controls in one that starts 260u in, so
that all controls line up. The tabs stand on the right, by the thumb, 80u wide, at the height of the handle that the
finger has just left.

On a glass wider than a phone's, a tablet's or a monitor's, all of this is as wide as on a phone, in the middle.

| Tab | Has, from the top |
|---|---|
| Screen | Move to monitor (only while one is plugged in), Zoom, Brightness, Refresh rate (only where the panel has a choice), Use the camera area (only where there is one) |
| Rotation | Rotate, Auto-rotate, Allowed directions |
| Input | Keyboard, Touch, Mouse speed |
| Android | Back to Android |
| More | About |

A monitor has no brightness, no camera, no touch and does not turn with the phone: those rows are left out there, not
greyed.

**Steps.** − and + go to the next value of a list, and the bar is that list, a segment each: tap one to go right
there. A value between two, from the command line, fills the bar up to the lower one. Zoom has 25 to a step,
brightness 10 and never under 10, the mouse's speed 25, 50, 75, 100, 125, 150, 200, 300, 500, 1000. Rotate goes
round, past the directions that are not allowed.

## 4. Stepping aside

Zoom, Brightness, the camera area, Rotate and Auto-rotate are seen on the desktop. The first tap on one's control
takes the rest of the page away and leaves, over the desktop:

- the row itself on a bar of its own, where it was, so the finger that tapped + taps it again without moving;
- ✕ and the tabs.

A tap on the desktop goes back to the page, and a tap on a tab to that one. ✕ closes all of it. The first times, a
note says "Tap the desktop to go back". Until it was done once: `zygone` keeps that (`hinted`). A tap on such a setting's name steps
aside without changing anything.

The others change nothing that is seen there, and the page stays. The keyboard is the exception: choosing it closes
the menu, as it is for typing now.

## 5. Touch

| Acts when the finger lands | Acts when it lifts on the same thing |
|---|---|
| tabs, −, +, a bar's segments | switches, choices, directions, buttons, ✕, a name, a tap beside everything |

A finger rests on the glass for 60 to 100 ms, longer than all the rest of a tap takes together. What lands at once
cannot be thought better of by sliding off, so it is only what one more tap undoes.

- A tap beside everything goes one step back: from a setting on its own to its page, from the page to the desktop.
- The value asked for is shown at once. If `zygone` has not answered with the same a second later (`ANSWER_MS`), the real
  one is shown, and the log has both.
- One tap asks once: what a tap does waits until its picture is out (`act()`), and then the slow part, a zoom's new
  pictures or the brightness, holds up nothing that a finger waits for.

Notes, at most one and for 2.6 seconds: "No other direction is allowed", "One direction has to stay", "The desktop is
on the monitor" or "on the phone".

## 6. The handle

A bar on the glass's side, 6u by 64u and 4u from the edge, on a layer of its own that only moves. Its zone is
32u by 88u: 6 mm on the S10, past the curve of its glass, where touches register. A touch that starts there never
reaches the guest. It is not there while the page is.

| State | Looks |
|---|---|
| rest | #111111 at 0.55, a 2u core of ink |
| untouched for 4 s | 0.45 of that |
| a finger on it | grown to 10u by 80u, so that its ends show past the fingertip |
| held still for 0.5 s | a 16u by 72u grip with three lines: it can be moved |

### Gestures

Measured from where the finger went down, in u, with `in` = travel toward the middle of the glass (`-dx` on the
right edge, `dx` on the left) and `dy` the travel along the edge.

| Phase | Event | Result |
|---|---|---|
| (down in the zone) | | **pressed**: draw held, start the `HOLD_MS` timer |
| pressed | lift, moved <= `SLOP` | **tap**: open the page  |
| pressed | `in >= SWIPE` and `in >= 1.5 x abs(dy)` | **swipe**: open the page **now**, not on lift; draw open; the rest of the touch is ignored |
| pressed | moved > `SLOP` any other way (along the edge, outward) | **cancelled**: draw rest; the rest of the touch is ignored, nothing on lift |
| pressed | timer fires, moved <= `SLOP` | **armed**: draw the grip in place |
| armed | moved > `SLOP` from where it was armed | **moving**: the grip's middle follows the finger at the grab offset, kept 20u from the sides and 84u from the top and bottom. Move the layer only (`panel->button(panel, NULL, ...)`) |
| armed | lift without moving | **nothing**: draw rest. This is what keeps a palm or a grip on the edge from opening anything |
| moving | lift | side = left if the grip's middle is left of W / 2, else right; `hy` = the grip's y; save with `CONTROL_BUTTON`; draw rest at the new place |

- The timer is a `wl_event_loop_add_timer` like the idle one; the long press needs it because a still finger sends
  no events. Cancel it on lift and on cancel.

Why a swipe opens at the threshold: the swipe is the deliberate gesture, and opening while the finger still travels
is what makes it feel like Samsung's edge panel instead of a button that waits for a lift.

What it costs: a touch that starts in the 32u x 88u zone never reaches the guest, so a window's scroll bar under it
cannot be dragged there. The zone is small and the handle can be moved; a scroll that starts there is cancelled and
does nothing, it does not move the handle.

The page is drawn, hidden, when a finger lands on the handle, and a lift only shows it.

On a monitor, and under a mouse, an arrow of 11.5u by 16u is drawn over the page, white with a 1.2u black line, as
the page covers the guest's own.

## 7. Speed

A tap is answered in the first refresh that Android can still make, and the work is arranged for that:

1. **Only what changed is drawn.** Two lists of rectangles are compared, and the rows of the glass where they differ get
   the number of this picture (`drawn[]` in `struct menu_state`).
2. **Straight into Android's picture.** `panel->menu_canvas()` lends one of four and says which number it has. Rows
   with a higher one are drawn, and nothing is copied.
3. **Ahead of the finger.** 50 ms after a picture the next one to be used is brought up to date, and the letters of the
   tabs not yet opened are made, a tab at a time. Not while a finger is down.
4. **The picture first.** It is out before the setting is asked for.
5. **The desktop under it rests.** Nothing of it is seen, so it is copied ten times a second and not at each refresh
   (`UNDER_MS` in `server.c`): a tap rarely waits behind a copy. The guest is told of each refresh as before, and its
   newest picture follows within one when the page goes.
6. **At the clock it takes.** While the page is there, `zygone` lets the scheduler run this one thread at a fast CPU's
   clock (`floor_thread()` in `floor.c`). It counts only while the thread runs, and it sleeps between taps.

How long each step takes on two phones, next to the least it could, is in [Benchmarks](../BENCHMARKS.md#the-menu).
