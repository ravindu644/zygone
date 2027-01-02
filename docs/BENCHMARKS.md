# Benchmarks

Why a benchmark score inside a desktop (vkmark, glmark2) tells you little under Zygone, or under any other app
that shows a Linux desktop on Android, and what to measure instead. What each phone did is on
[Devices](DEVICES.md).

## What a score inside a desktop measures

vkmark draws in mailbox mode unless you pass `-p` (vkmark `src/options.cpp`, "default: mailbox"): it draws a
new frame as soon as it has a free buffer, and counts every frame it drew. The compositor shows one frame per
refresh, so at 2,000 or 8,000 frames a second nearly every frame is replaced before anyone sees it. Inside a
desktop the score is how fast the compositor (KWin, for Plasma) turns each frame round, not the GPU's speed
and not how smooth the desktop is. This is read from vkmark's and Mesa's code; glmark2's code was not read.

It also depends on the Mesa build, the KWin version, the session, the desktop's size and the flags. It decides
nothing, and this page names no winner between Zygone, Anland and DroidDeck.

- **Adreno 735** (POCO F6, Android 16), 21 December 2026: about 8k straight on Zygone's socket, about 2k
  inside Plasma under Zygone, about 3k inside Anland's Plasma, about 3.5k inside DroidDeck's. Each app ran its
  own Mesa, KWin, flags and desktop size (DroidDeck's session was 1,600x720; Zygone's Plasma covered the whole
  panel), so this is not a ranking. A trace showed KWin's main thread woken about 785 times a second by
  `kgsl-events`, and vkmark asleep 47 % of the time.
- **Adreno 610**, Debian 13, Plasma, `vkmark -b cube -b clear`: Zygone with lfdevs' kgsl GL
  driver about 5,400 in a fast session, Zink on Turnip about 1,000, Zink on DD-Turnip 1.8.0 about 510;
  DroidDeck 0.8.0085's own desktop on DD-Turnip 1,865, 1,939 and 1,926. Zygone's sessions alone ranged 1,864
  to 1,931 and 5,048 to 6,595, so DroidDeck sits inside Zygone's own spread.
- **One setup, a different score each session.** On the Adreno 610 the same Plasma, Mesa and vkmark landed at
  about 900, 1,200, 2,000, 5,000 or 6,500, and stayed there until Plasma restarted. With the clock held at 1,114.8
  MHz, vkmark's GPU work took 152 µs a batch in a fast session and 687 to 751 µs in a slow one. Why is not
  proven. The score fell to a seventh; the frames on Zygone's layer, 1,389 to 1,546 against 1,730 to 1,790, by
  about a sixth.

**Anland skips KWin's wait for the GPU.** Its patched KWin, with `ANLAND_SKIP_IMPLICIT_SYNC_WAIT=1` (always
set by its start scripts; tags 5.20 to 5.24 and `main` at [`457a396`](https://github.com/SuperTurtleDev/anland/commit/457a396b8ecb615e82978eb2081cb77a71b6037d)), takes a client's buffer before the
client's GPU work is done. vkmark gets its buffers back sooner and counts more frames; not one more reaches
the panel. On Adreno with kgsl, whose driver ignores the fences that would order the work, KWin can then read
a buffer still being drawn (from the code; not seen on a phone). Its frame counts mislead too: on an
Adreno 610 Anland 5.24's counter and SurfaceFlinger both said 88 to 89 fps while the shell drew 32, since it sends a
picture every refresh. DroidDeck's four KWin patches touch none of the waiting or pacing code: its KWin waits
like Zygone's.

## What to measure instead

**Frames on Zygone's layers.** As root on the phone:

```
dumpsys SurfaceFlinger --timestats -enable -clear
# use the desktop for 10 to 20 seconds
dumpsys SurfaceFlinger --timestats -dump > /data/local/tmp/ts.txt
dumpsys SurfaceFlinger --timestats -disable -clear
```

Find `layerName = zygone picture` (a GPU desktop shown without a copy) or `zygone pixels` (copied pictures).
`totalFrames` divided by the seconds is the frame rate you saw. Zygone sends a picture only when the desktop
drew a new one, so its count is real frames. `droppedFrames` does not count pictures replaced before they were
shown. Not `dumpsys SurfaceFlinger --latency`: it gives zeros for the picture layer on Android 15, and keeps
only 127 frames, 1.4 s at 90 Hz.

**Frame pacing.** The same dump has a `present2present` histogram per layer. The share of frames in the bucket
of one refresh (11 ms at 90 Hz) is how smooth it looked.

**The drag test.** Drag a Dolphin window round in a circle for 6 seconds, twice, and read frames and pacing.
Go round, not back and forth, and turn KWin's window snapping off: a finger stops at both ends, and KWin holds
a window at its snap zones. Results per phone are on [Devices](DEVICES.md#dragging-a-window). A dragged window
measures the desktop, not the programs in it: on an Adreno 610 KWin moved a window at 84 to 88 fps while
every client under it got 45. Count a client's own frames too.

**CPU and GPU load.** A copy shows up here first.

- `adb logcat -s zygone` has a line that begins with "the desktop is shown" or "the desktop is copied", and
  why.
- `top -H` as root gives each thread's share of a core. Zygone's screen runs in an `app_process`.
- Adreno: `/sys/class/kgsl/kgsl-3d0/gpu_busy_percentage` and `clock_mhz`. A Mali in a Samsung Exynos:
  `/sys/kernel/gpu/gpu_busy`.

**Look at the panel.** Logs are not proof: SurfaceFlinger once reported 90 fps over a black panel. A
screenshot is drawn by SurfaceFlinger's GPU, so it can look right while the panel shows wrong colours.

## The menu

How long a tap on [Zygone's menu](INPUT.md#zygones-menu) takes, in milliseconds from the kernel's touch event until the
picture is handed to Android, and until Android says it was on the panel. Median of 14 to 70 taps of a kind, and the worst.
2 January 2027, both phones at 60 Hz with Android's UI on. "Least" is a touch answered by moving a small layer one
pixel, which draws nothing: no menu can be faster.

| Tap | A16, handed over | A16, seen | A01, handed over | A01, seen |
|---|---|---|---|---|
| Least | 2.0, 2.6 | 26, 46 | 1.4, 2.0 | 26, 37 |
| The handle: the page opens | 1.1, 2.5 | 26, 48 | 1.2, 1.5 | 22, 33 |
| Another tab | 5.0, 6.3 | 29, 37 | 5.7, 8.3 | 30, 41 |
| − or +, the page stays | 3.6, 4.9 | 27, 35 | 3.0, 3.9 | 26, 34 |
| Zoom's − over the desktop | 3.7, 4.5 | 30, 38 | 3.1, 3.9 | 24, 35 |
| A switch | 5.1, 6.3 | 42, 53 | 4.8, 5.8 | 30, 37 |
| The menu of 2.0.0: open | 60, 64 | 81, 93 | 109, 110 | 131, 136 |
| The menu of 2.0.0: another tab | 20, 25 | 42, 67 | 47, 59 | 72, 80 |
| The menu of 2.0.0: zoom | 48, 57 | 76, 92 | 106, 115 | 130, 141 |

- The menu of 2.0.0 acted when the finger lifted, and its times count from there. Tabs, − and + act when it lands now, so
  the 60 to 100 ms that a finger rests are saved as well.
- **Under a desktop that draws all the time** (Clawd) the medians are the same. The worst is up to 5 ms more, for a tap that
  comes while a guest's picture is being copied. "Least" is seen after 40 ms there: Android shows a layer's change later
  while another one changes at each refresh, and the page makes the desktop under it do that ten times a second only.
- **After 5 seconds of rest** the first tap is as fast as the others.
- **What is left is writing the pixels.** A page takes 3.2 ms to draw on the A16, and filling one buffer of that size with one
  colour took 3.4 there; on the A01 3.4, and copying one 2.3. So about one change of tab in five is seen a refresh later
  than "least" would be.

## If you run a benchmark anyway

- Run the same command each time, restart the desktop a few times, and give the range, not one number.
- With `vkmark -p fifo`, vkmark also waits for the desktop's frame callbacks. Its score under Zygone in that
  mode was not measured.
- Check that the desktop is shown without a copy, and hold the GPU clock the same in both setups.

---

Previous: [Devices](DEVICES.md)
