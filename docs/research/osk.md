# The on-screen keyboard: build spec

> [!NOTE]
> Written on 20 December 2026 by a design agent for variant B, "Phone keyboard with a terminal strip", which
> Ravindu picked on the design canvas over a full PC layout (A) and swipe-to-corner keys (C). Built as written,
> with these changes:
> - More's rows are Android, Keyboard, Use the camera area, Brightness, so the two switches sit together.
> - Shift locked is Caps Lock, which is not Shift, so a "+Shift" key still sends its own Shift then (section 8
>   said nothing extra).
> - The strip's keys get no bubble: there is no room above them in the keyboard's picture.
> - After trying it on the S10, Ravindu changed the layout: Hide is a key beside Fn on every page (one tap, its
>   glyph alone), `-` takes `~`'s place in the strip, `~` takes `_`'s place on ?123 page 1 (Shift and `-` give
>   `_`). Fn's second row is on the ten columns of F1 to F10: F11, F12, Super across four columns, Ins, Del,
>   PrtSc (`KEY_SYSRQ`) and Menu (`KEY_COMPOSE`), which leaves Home, End, PgUp and PgDn wider in its third. The tables below are the first layout; `osk.c`'s are the one built.

Design canvas: https://claude.ai/artifact/M4rzHYwMMDimy7tf5iB7jx. Board "B. Phone keys + terminal strip: live" can be
played: type into a fake terminal, switch layers, hide it. The canvas draws 1 CSS px = 1u.

The keyboard every phone user already knows (four rows, Shift row, a layer key, space, Enter), kept phone-short,
plus one fixed strip on top with Esc, Tab, Ctrl, Alt, |, ~ and the four arrows, so the common terminal keys never
need a layer. `-` `.` `/` sit on the bottom row of every layer. Everything else lives in ?123 (two pages) and Fn.

Boards: `B-Live.dc.html` (360 x 780, playable), `B-States.dc.html` (4400 x 892, ten phones),
`B-Landscape.dc.html` (2580 x 472, three phones). All numbers are in u (1 CSS px on the boards).

## 1. Frame

- **Docked, not floating.** The keyboard is its own layer, full panel width, at the bottom. While it is up the guest
  is resized to the space above it, as Android's own keyboard does: portrait 360 x 530u, landscape 780 x 166u.
  Each open or close is one resize.
- Height `KB`: **portrait 250u, landscape 194u.** Layer buffer `W x KB` at `y = H - KB`.
- Z order: guest, keyboard, handle, card. The card still takes every touch while it is open (menu.md part 2, hit order).
- Side insets 12u (`E`), bottom 12u. Gap between keys `G = 4u` across, 6u between rows (4u in landscape).

| | Portrait | Landscape |
|---|---|---|
| top hairline | y 0, 1u | y 0, 1u |
| strip | y 8 to 44 (36u) | y 6 to 36 (30u) |
| R1 | y 52 to 94 (42u) | y 42 to 74 (32u) |
| R2 | y 100 to 142 | y 78 to 110 |
| R3 | y 148 to 190 | y 114 to 146 |
| R4 | y 196 to 238 | y 150 to 182 |
| bottom inset | 238 to 250 | 182 to 194 |

Grid (y is keyboard coordinates, x is panel coordinates):

| Name | Portrait | Landscape | Formula |
|---|---|---|---|
| `U` narrow key | 30 | 72 | `(W - 2E - 9G) / 10` |
| `STEP` | 34 | 76 | `U + G` |
| `HALF` a-row stagger | 17 | 38 | `STEP / 2` |
| `WIDE` Shift, Bksp, layer key, Enter | 47 | 110 | `U + HALF` |
| `X1` first narrow key after a wide one | 63 | 126 | `E + WIDE + G` |
| space | 98 | 224 | `3U + 2G` |
| nav key (Fn R3) | 35 | 84 | `(W - 2E - 2 WIDE - 12 - 5G) / 6`, 6u gaps to Shift and Bksp |

Strip, R1 and the 10-key rows: `x = E + i x STEP`. R2 of Letters: `x = E + HALF + i x STEP`. R3 and R4: the wide key
at `E`, narrow keys from `X1` in steps of `STEP`, the right wide key at `W - E - WIDE`. R4's `.` and `/` share
columns with R3's `n` and `m`, and the space spans `c v b`.

**30u keys are a deliberate choice**: 10 keys, 9 gaps and two 12u insets make exactly 360. The hit zones are wider
than the keys (section 2), 34u for an inner key.

## 2. Touch

- Vertical bands split at the middle of each gap. Portrait: strip 0 to 48, R1 48 to 97, R2 97 to 145, R3 145 to
  193, R4 193 to 250. Landscape: 0 to 39, 39 to 76, 76 to 112, 112 to 148, 148 to 194.
- Across, a key owns up to the middle of the gap on each side. The first key of a row reaches x 0 and the last
  reaches W, so `a` and `l` own the stagger and the outer keys own the 12u inset.
- A finger belongs to the key it went down on until it lifts. Sliding does not change key.
- Every finger is tracked on its own (multitouch): needed for rollover and for holding a layer key.
- Character, space, Esc, Tab, arrow, nav, F and Enter keys: **key down on touch down, key up on lift.** Repeat is the
  client's, from `wl_keyboard.repeat_info`, as for a USB keyboard. Modifier and layer keys act on touch down.
  The Hide key acts on lift.

## 3. Colours (menu.md tokens)

| Part | Look |
|---|---|
| keyboard ground | `sheet` (#000000 at 0.88), full layer |
| top hairline | `sheet-edge`, 1u at y 0 |
| key | `key` #262626, rounded rect radius 8u, label `ink` |
| key under a finger | `key-pressed` #f2f2f2, label `ink-dark` |
| space caption | `label` #a8a8a8 (ink-dark while pressed) |
| modifier **once** | `key` fill plus a 1.5u frame in `ink` (outline = rounded frame, outer radius 8u), label `ink` |
| modifier **locked** | `selected` #f2f2f2 fill, label `ink-dark`, plus a bar: capsule 14u x 3u, `ink-dark`, centred, bottom 4u above the key's bottom |
| Fn key while Fn is the layer | `selected` fill, `ink-dark`, no bar |
| bubble | rounded rect 44u x 48u, radius 10u, `key-pressed`, label 24u `ink-dark` |

Off, once and locked read as grey, outlined, solid. The bar repeats "locked" for anyone who cannot tell grey shades.

## 4. Type and glyphs

Cantarell regular, centred in the key: characters 18u; words 13u (Esc, Tab, Ctrl, Alt, ?123, ABC, Fn, 1/2, 2/2,
F1 to F12, Super, Hide keyboard); Home, End, PgUp, PgDn, Ins, Del 12u; the space shows the layout's name,
"English (US)", 11u in `label`. The Hide key draws its glyph (20u) then 8u then its text, the pair centred.

Glyphs on the 24u grid, round caps and joins (menu.md section 6 rules):

| Name | Box, stroke | Construction |
|---|---|---|
| `left` | 18u, 2 | segments (19,12)-(5,12), (11,6)-(5,12), (5,12)-(11,18) |
| `right` | 18u, 2 | `left` mirrored about x 12 |
| `up` | 18u, 2 | segments (12,19)-(12,5), (6,11)-(12,5), (12,5)-(18,11) |
| `down` | 18u, 2 | `up` mirrored about y 12 |
| `shift` | 20u, 1.75 | closed polyline (12,3.5) (20.5,12) (16,12) (16,20) (8,20) (8,12) (3.5,12) |
| `bksp` | 22u, 1.75 | closed polyline (8,5) (21,5) (21,19) (8,19) (2,12); segments (12,9.5)-(17,14.5), (17,9.5)-(12,14.5) |
| `enter` | 20u, 2 | polyline (19,5) (19,13) (5,13); segments (9,9)-(5,13), (5,13)-(9,17) |
| `hide` | 20u, 1.75 | rounded-rect outline x 2..22, y 3..15, radius 2; filled circles r 1 at (6,7) (10,7) (14,7) (18,7); segment (8,11)-(16,11) stroke 2; chevron (9,18.5)-(12,21.5)-(15,18.5) |
| `keyboard` (More row) | 20u, 1.75 | rounded-rect outline x 2..22, y 6..18, radius 2.5; filled circles r 1 at (6,10) (10,10) (14,10) (18,10); segment (8,14)-(16,14) stroke 2 |

No filled polygon anywhere: Shift's states are the key's colours, not a filled arrow.

## 5. The strip

Ten keys, the same on every layer, **fixed, no sideways scroll**: Esc, Tab, Ctrl, Alt, |, ~, left, down, up, right.

- A scrolling strip would hide Esc or an arrow exactly when it is needed, and a fixed one is learnt by the thumbs.
  Ten keys fit the letter grid exactly, so the strip lines up with q to p.
- `|` and `~` go in the strip because they have no other home without a layer. `-`, `/` and `.` are the three most
  typed symbols in a shell (flags, paths, `./`, `../`), so they get real keys on the bottom row of every layer
  instead, where Shift also gives `_`, `?` and `>` for free.
- Arrows in vim order (h j k l = left, down, up, right). Up, the history key, is second from the right edge, under
  the right thumb.
- Ctrl and Alt are modifiers (section 8). Esc, Tab and the arrows repeat when held.

## 6. Layers

Four layers. Every layer has the strip, a Backspace at R3's right and the same R4 (only its first two keys change).

- **Letters**: QWERTY.
- **?123 page 1**: digits, then the 17 symbols a shell types most: `$ " ' > < & * = _ : ; ( ) # @ \ !`.
- **?123 page 2**: the other ten: `{ } [ ] + % ^ , ? backquote`. **The page key swaps R2 only.** Digits (R1) and
  `* " ' : ; < >` (R3) stay put on both pages, so `2>&1`, `${1}` or `[ "$x" = 1 ]` never send you back for a digit
  or a quote, and page 2 has no empty keys.
- **Fn**: F1 to F12, Super, Home, End, PgUp, PgDn, Ins, Del, Shift (Shift+PgUp scrolls foot, Shift+Ins pastes),
  and the Hide keyboard key.

All 32 ASCII symbols are reachable: `| ~` strip; `- . /` R4; 17 on page 1; 10 on page 2; `_ > ?` also through
Shift on R4.

"+Shift" below means the US keymap needs Shift for that character (section 8 says how it is sent).

### Portrait key tables

Each cell: label, what it sends, x, width. y and height are per row (keyboard coordinates).

**Letters**

| Row | y, h | Keys: label `code` x/w |
|---|---|---|
| strip | 8, 36 | Esc `KEY_ESC` 12/30, Tab `KEY_TAB` 46/30, Ctrl `KEY_LEFTCTRL` 80/30, Alt `KEY_LEFTALT` 114/30, &#124; `KEY_BACKSLASH +Shift` 148/30, ~ `KEY_GRAVE +Shift` 182/30, `left` `KEY_LEFT` 216/30, `down` `KEY_DOWN` 250/30, `up` `KEY_UP` 284/30, `right` `KEY_RIGHT` 318/30 |
| R1 | 52, 42 | q `KEY_Q` 12/30, w `KEY_W` 46/30, e `KEY_E` 80/30, r `KEY_R` 114/30, t `KEY_T` 148/30, y `KEY_Y` 182/30, u `KEY_U` 216/30, i `KEY_I` 250/30, o `KEY_O` 284/30, p `KEY_P` 318/30 |
| R2 | 100, 42 | a `KEY_A` 29/30, s `KEY_S` 63/30, d `KEY_D` 97/30, f `KEY_F` 131/30, g `KEY_G` 165/30, h `KEY_H` 199/30, j `KEY_J` 233/30, k `KEY_K` 267/30, l `KEY_L` 301/30 |
| R3 | 148, 42 | `shift` `KEY_LEFTSHIFT` 12/47, z `KEY_Z` 63/30, x `KEY_X` 97/30, c `KEY_C` 131/30, v `KEY_V` 165/30, b `KEY_B` 199/30, n `KEY_N` 233/30, m `KEY_M` 267/30, `bksp` `KEY_BACKSPACE` 301/47 |
| R4 | 196, 42 | ?123 `layer ?123 p1` 12/47, Fn `layer Fn` 63/30, - `KEY_MINUS` 97/30, space `KEY_SPACE` 131/98, . `KEY_DOT` 233/30, / `KEY_SLASH` 267/30, `enter` `KEY_ENTER` 301/47 |

**?123 page 1**

| Row | y, h | Keys: label `code` x/w |
|---|---|---|
| strip | 8, 36 | as Letters |
| R1 | 52, 42 | 1 `KEY_1` 12/30, 2 `KEY_2` 46/30, 3 `KEY_3` 80/30, 4 `KEY_4` 114/30, 5 `KEY_5` 148/30, 6 `KEY_6` 182/30, 7 `KEY_7` 216/30, 8 `KEY_8` 250/30, 9 `KEY_9` 284/30, 0 `KEY_0` 318/30 |
| R2 | 100, 42 | @ `KEY_2 +Shift` 12/30, # `KEY_3 +Shift` 46/30, $ `KEY_4 +Shift` 80/30, _ `KEY_MINUS +Shift` 114/30, & `KEY_7 +Shift` 148/30, = `KEY_EQUAL` 182/30, ! `KEY_1 +Shift` 216/30, ( `KEY_9 +Shift` 250/30, ) `KEY_0 +Shift` 284/30, \ `KEY_BACKSLASH` 318/30 |
| R3 | 148, 42 | 1/2 `page 2` 12/47, * `KEY_8 +Shift` 63/30, " `KEY_APOSTROPHE +Shift` 97/30, ' `KEY_APOSTROPHE` 131/30, : `KEY_SEMICOLON +Shift` 165/30, ; `KEY_SEMICOLON` 199/30, < `KEY_COMMA +Shift` 233/30, > `KEY_DOT +Shift` 267/30, `bksp` `KEY_BACKSPACE` 301/47 |
| R4 | 196, 42 | as Letters, except: ABC `layer letters` 12/47, Fn `layer Fn` 63/30 |

**?123 page 2**

| Row | y, h | Keys: label `code` x/w |
|---|---|---|
| strip | 8, 36 | as Letters |
| R1 | 52, 42 | 1 `KEY_1` 12/30, 2 `KEY_2` 46/30, 3 `KEY_3` 80/30, 4 `KEY_4` 114/30, 5 `KEY_5` 148/30, 6 `KEY_6` 182/30, 7 `KEY_7` 216/30, 8 `KEY_8` 250/30, 9 `KEY_9` 284/30, 0 `KEY_0` 318/30 |
| R2 | 100, 42 | { `KEY_LEFTBRACE +Shift` 12/30, } `KEY_RIGHTBRACE +Shift` 46/30, [ `KEY_LEFTBRACE` 80/30, ] `KEY_RIGHTBRACE` 114/30, + `KEY_EQUAL +Shift` 148/30, % `KEY_5 +Shift` 182/30, ^ `KEY_6 +Shift` 216/30, , `KEY_COMMA` 250/30, ? `KEY_SLASH +Shift` 284/30, &#96; `KEY_GRAVE` 318/30 |
| R3 | 148, 42 | as page 1, except: 2/2 `page 1` 12/47 |
| R4 | 196, 42 | as Letters, except: ABC `layer letters` 12/47, Fn `layer Fn` 63/30 |

**Fn**

| Row | y, h | Keys: label `code` x/w |
|---|---|---|
| strip | 8, 36 | as Letters |
| R1 | 52, 42 | F1 `KEY_F1` 12/30, F2 `KEY_F2` 46/30, F3 `KEY_F3` 80/30, F4 `KEY_F4` 114/30, F5 `KEY_F5` 148/30, F6 `KEY_F6` 182/30, F7 `KEY_F7` 216/30, F8 `KEY_F8` 250/30, F9 `KEY_F9` 284/30, F10 `KEY_F10` 318/30 |
| R2 | 100, 42 | F11 `KEY_F11` 12/30, F12 `KEY_F12` 46/30, Super `KEY_LEFTMETA` 80/47, `hide` + "Hide keyboard" `hide` 131/217 |
| R3 | 148, 42 | `shift` `KEY_LEFTSHIFT` 12/47, Home `KEY_HOME` 65/35, End `KEY_END` 104/35, PgUp `KEY_PAGEUP` 143/35, PgDn `KEY_PAGEDOWN` 182/35, Ins `KEY_INSERT` 221/35, Del `KEY_DELETE` 260/35, `bksp` `KEY_BACKSPACE` 301/47 |
| R4 | 196, 42 | as Letters, except: ABC `layer letters` 12/47, Fn `layer Fn` 63/30 |

### Landscape key tables

Each cell: label, what it sends, x, width. y and height are per row (keyboard coordinates).

**Letters**

| Row | y, h | Keys: label `code` x/w |
|---|---|---|
| strip | 6, 30 | Esc `KEY_ESC` 12/72, Tab `KEY_TAB` 88/72, Ctrl `KEY_LEFTCTRL` 164/72, Alt `KEY_LEFTALT` 240/72, &#124; `KEY_BACKSLASH +Shift` 316/72, ~ `KEY_GRAVE +Shift` 392/72, `left` `KEY_LEFT` 468/72, `down` `KEY_DOWN` 544/72, `up` `KEY_UP` 620/72, `right` `KEY_RIGHT` 696/72 |
| R1 | 42, 32 | q `KEY_Q` 12/72, w `KEY_W` 88/72, e `KEY_E` 164/72, r `KEY_R` 240/72, t `KEY_T` 316/72, y `KEY_Y` 392/72, u `KEY_U` 468/72, i `KEY_I` 544/72, o `KEY_O` 620/72, p `KEY_P` 696/72 |
| R2 | 78, 32 | a `KEY_A` 50/72, s `KEY_S` 126/72, d `KEY_D` 202/72, f `KEY_F` 278/72, g `KEY_G` 354/72, h `KEY_H` 430/72, j `KEY_J` 506/72, k `KEY_K` 582/72, l `KEY_L` 658/72 |
| R3 | 114, 32 | `shift` `KEY_LEFTSHIFT` 12/110, z `KEY_Z` 126/72, x `KEY_X` 202/72, c `KEY_C` 278/72, v `KEY_V` 354/72, b `KEY_B` 430/72, n `KEY_N` 506/72, m `KEY_M` 582/72, `bksp` `KEY_BACKSPACE` 658/110 |
| R4 | 150, 32 | ?123 `layer ?123 p1` 12/110, Fn `layer Fn` 126/72, - `KEY_MINUS` 202/72, space `KEY_SPACE` 278/224, . `KEY_DOT` 506/72, / `KEY_SLASH` 582/72, `enter` `KEY_ENTER` 658/110 |

**?123 page 1**

| Row | y, h | Keys: label `code` x/w |
|---|---|---|
| strip | 6, 30 | as Letters |
| R1 | 42, 32 | 1 `KEY_1` 12/72, 2 `KEY_2` 88/72, 3 `KEY_3` 164/72, 4 `KEY_4` 240/72, 5 `KEY_5` 316/72, 6 `KEY_6` 392/72, 7 `KEY_7` 468/72, 8 `KEY_8` 544/72, 9 `KEY_9` 620/72, 0 `KEY_0` 696/72 |
| R2 | 78, 32 | @ `KEY_2 +Shift` 12/72, # `KEY_3 +Shift` 88/72, $ `KEY_4 +Shift` 164/72, _ `KEY_MINUS +Shift` 240/72, & `KEY_7 +Shift` 316/72, = `KEY_EQUAL` 392/72, ! `KEY_1 +Shift` 468/72, ( `KEY_9 +Shift` 544/72, ) `KEY_0 +Shift` 620/72, \ `KEY_BACKSLASH` 696/72 |
| R3 | 114, 32 | 1/2 `page 2` 12/110, * `KEY_8 +Shift` 126/72, " `KEY_APOSTROPHE +Shift` 202/72, ' `KEY_APOSTROPHE` 278/72, : `KEY_SEMICOLON +Shift` 354/72, ; `KEY_SEMICOLON` 430/72, < `KEY_COMMA +Shift` 506/72, > `KEY_DOT +Shift` 582/72, `bksp` `KEY_BACKSPACE` 658/110 |
| R4 | 150, 32 | as Letters, except: ABC `layer letters` 12/110, Fn `layer Fn` 126/72 |

**?123 page 2**

| Row | y, h | Keys: label `code` x/w |
|---|---|---|
| strip | 6, 30 | as Letters |
| R1 | 42, 32 | 1 `KEY_1` 12/72, 2 `KEY_2` 88/72, 3 `KEY_3` 164/72, 4 `KEY_4` 240/72, 5 `KEY_5` 316/72, 6 `KEY_6` 392/72, 7 `KEY_7` 468/72, 8 `KEY_8` 544/72, 9 `KEY_9` 620/72, 0 `KEY_0` 696/72 |
| R2 | 78, 32 | { `KEY_LEFTBRACE +Shift` 12/72, } `KEY_RIGHTBRACE +Shift` 88/72, [ `KEY_LEFTBRACE` 164/72, ] `KEY_RIGHTBRACE` 240/72, + `KEY_EQUAL +Shift` 316/72, % `KEY_5 +Shift` 392/72, ^ `KEY_6 +Shift` 468/72, , `KEY_COMMA` 544/72, ? `KEY_SLASH +Shift` 620/72, &#96; `KEY_GRAVE` 696/72 |
| R3 | 114, 32 | as page 1, except: 2/2 `page 1` 12/110 |
| R4 | 150, 32 | as Letters, except: ABC `layer letters` 12/110, Fn `layer Fn` 126/72 |

**Fn**

| Row | y, h | Keys: label `code` x/w |
|---|---|---|
| strip | 6, 30 | as Letters |
| R1 | 42, 32 | F1 `KEY_F1` 12/72, F2 `KEY_F2` 88/72, F3 `KEY_F3` 164/72, F4 `KEY_F4` 240/72, F5 `KEY_F5` 316/72, F6 `KEY_F6` 392/72, F7 `KEY_F7` 468/72, F8 `KEY_F8` 544/72, F9 `KEY_F9` 620/72, F10 `KEY_F10` 696/72 |
| R2 | 78, 32 | F11 `KEY_F11` 12/72, F12 `KEY_F12` 88/72, Super `KEY_LEFTMETA` 164/110, `hide` + "Hide keyboard" `hide` 278/490 |
| R3 | 114, 32 | `shift` `KEY_LEFTSHIFT` 12/110, Home `KEY_HOME` 128/84, End `KEY_END` 216/84, PgUp `KEY_PAGEUP` 304/84, PgDn `KEY_PAGEDOWN` 392/84, Ins `KEY_INSERT` 480/84, Del `KEY_DELETE` 568/84, `bksp` `KEY_BACKSPACE` 658/110 |
| R4 | 150, 32 | as Letters, except: ABC `layer letters` 12/110, Fn `layer Fn` 126/72 |

## 7. Switching layers

| Key | Tap | Hold, and tap other keys with another finger |
|---|---|---|
| ?123 (Letters R4) | to page 1, stays | page 1 while held; back to Letters on lift |
| ABC (?123 and Fn, R4) | to Letters, stays | Letters while held, then back |
| 1/2, 2/2 (?123 R3) | to the other page, stays | the other page while held, then back |
| Fn (R4, every layer) | to Fn, stays; on Fn, back to the layer Fn was entered from | Fn while held, then back |

- A layer key goes down: switch at once and remember the layer before. Another key goes down while it is held: mark
  it used. The layer key lifts: if used, go back; if not, stay (a tap).
- **No auto-return after a symbol.** `2>&1` is four symbols in a row; a keyboard that jumps back after each would
  fight the shell. Holding is the one-symbol path (`$HOME`: hold ?123, tap $, lift, type HOME).
- Layer keys send nothing to the client. Opening the keyboard always starts on Letters with every modifier off.

## 8. Modifiers

Shift `KEY_LEFTSHIFT`, Ctrl `KEY_LEFTCTRL`, Alt `KEY_LEFTALT`, Super `KEY_LEFTMETA`.

- **Each tap moves off, once, locked, off.** No double-tap timer, so the result never depends on speed.
- **Ctrl, Alt, Super**: entering once sends the key down; returning to off sends it up. The client sees a person
  holding the key. Once goes back to off after the key up of the next non-modifier key (character, space, Esc, Tab,
  arrow, F, nav or Enter), or as another goes down before that. One that was down before it does not count. Several
  once modifiers combine and drop together: Ctrl once, Alt once, then T is Ctrl+Alt+T. Locked stays down until tapped.
- **Shift**: once works as above. Locked is **Caps Lock**: on entering it, send `KEY_LEFTSHIFT` up, then
  `KEY_CAPSLOCK` down and up; on leaving it, `KEY_CAPSLOCK` down and up again. Caps changes letters only, so locked
  Shift never turns `-` into `_` in the middle of a command.
- **A "+Shift" character with Shift off** (`|`, `$`, `@`...): send `KEY_LEFTSHIFT` down, the key down; on lift the
  key up, then `KEY_LEFTSHIFT` up. If another key goes down before that, `KEY_LEFTSHIFT` goes up first: it is not
  that key's. With Shift once or locked nothing extra is sent.
- **Labels follow the state.** Shift once: every key shows its shifted label (q to Q, `-` to `_`, `/` to `?`,
  `1` to `!`, `=` to `+`). Caps Lock: letters only. "+Shift" keys look the same either way. Ctrl, Alt and Super do
  not change labels.
- Super tapped all the way round sends a lone Super press and release, which KDE reads as "open the launcher".
  That is a free launcher key, not a bug.
- **Hiding the keyboard** takes every modifier to off by the rules above (Caps Lock included) and lifts any key still
  down, so nothing stays held in the client.

## 9. Pressed and the bubble

- A key shows `key-pressed` from touch down to lift.
- Portrait only, character keys only (not space): a bubble at `x = clamp(key centre - 22, 4, W - 48)`,
  `y = key top - 52`, so R1's bubble sits at y 0 over the strip and never leaves the keyboard buffer. It shows the
  label the key will type. Landscape has none: a 72u key is wider than a fingertip.

## 10. Opening and closing

**From the menu.** The More list gains a row 0, **Keyboard**: glyph `keyboard`, label "Keyboard", and the Camera
row's switch (40u x 24u track, 18u knob; on when the keyboard is up). The rows become Keyboard, Brightness, Camera,
Android. Four rows is what menu.md part 3, section 6 (scrolling, `draw_picture`) was written for: `most = 48`,
thumb `max(24, 144 x 144 / 192) = 108u`. Hit zone: the whole row. A tap toggles the keyboard **and closes the
card**, unlike Camera: the next thing anyone does after it is type or read, and the card would be in the way.

**From the keyboard.** Fn, then **Hide keyboard** (Fn R2, the wide key). Two taps on purpose: in a terminal-only
session a hidden keyboard means no input at all, so a stray thumb must never hide it, and bringing it back is also
two taps (handle, Keyboard row). Acts on lift.

**The handle while the keyboard is up.** Part 2's handle range ends above the keyboard, so its zone never covers a
key:

```
keyboard up:    hy = 84 + (H - KB - 136) x place / 1000      range 84 to H - KB - 52
keyboard down:  hy = 84 + (H - 168) x place / 1000           as built
```

At the default place 720: portrait 368 (up) or 525 (down), landscape 106 (up). `place` is unchanged, so the handle
comes back to its old height when the keyboard hides. The card keeps its rule, `y = hy - 116` clamped to
`[12, H - 12 - 232]` on the whole panel: portrait 252, wholly above the keyboard; landscape it overlaps the keyboard
and wins, as the card always does.

## 11. More layouts later

A layout is a label table plus Zygone's xkb keymap; the slots and geometry never change. Every character key stores
per layout: evdev code, Shift flag, AltGr flag (sent as `KEY_RIGHTALT` around the key, like Shift), and its two
labels (plain, shifted). Letters get their labels from the layout too (German swaps the y and z labels). The space
caption is the layout's name. Nothing in this design is US-only except today's table.

## 12. Not decided here

- 30u keys (34u hit zones) need a thumb test on the A16 before the numbers are final.
- Landscape leaves the guest 166u, about nine lines of foot. A split or smaller landscape keyboard is the next
  step if that is too little.
- A USB keyboard at the same time: both feed the same xkb state, but a held USB Shift will not light the on-screen
  Shift.
- Long-press alternates (hold `-` for `_`) are left out: hold already means repeat.

## The live board

Plays as described: letters, Shift once and Caps, Ctrl, Alt and Super latches, all four layers, hold-a-layer (on a
touch screen, two fingers), repeat on held keys, bubble, Hide keyboard, the handle, and the More card's Keyboard
row. The fake shell knows `ls`, `cd`, `pwd`, `echo`, `cat notes.txt`, `uname -a`, `whoami`, `clear`, Tab
completion, history on up and down, Ctrl+C, L, A, E, U, K, W, D, and Alt+B, F.
