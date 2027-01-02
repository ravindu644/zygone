#!/bin/bash
# Runs the server on a fake panel against stock clients. usage: run.sh OUTPUT_DIR
set -uo pipefail
cd "$(dirname "$0")/.."
BIN=$1 W=1080 H=2340 HZ=90 T=$(mktemp -d) FAILED=0
cleanup() { kill $(jobs -p) 2>/dev/null; wait 2>/dev/null; rm -rf "$T"; }
trap cleanup EXIT
# With the sanitizers on: the clients end right away, only the server has to clean up after itself.
export ASAN_OPTIONS=detect_leaks=0

server() { # runs until its last window is gone
    rm -f "$T/socket"; [ -p "$T/touch" ] || mkfifo "$T/touch" "$T/device" "$T/control" "$T/pad" "$T/pen"
    ASAN_OPTIONS=detect_leaks=1 "$BIN/fake-panel" "$T/socket" $W $H $HZ "$T/image" "$T/touch" ${DEVICE:+"$T/device"} >"$T/log" 2>&1 & SERVER=$!
    for _ in $(seq 50); do [ -S "$T/socket" ] && return; sleep 0.1; done
}
check() { # NAME COMMAND...
    local name=$1; shift
    if "$@" >"$T/out" 2>&1; then echo "ok    $name"; else echo "FAIL  $name"; sed 's/^/      /' "$T/out" "$T/log"; FAILED=1; fi
}
not_in() { ! grep -i "$2" "$1"; } # FILE TEXT
ended() { timeout 5 tail --pid=$SERVER -f /dev/null && wait $SERVER; }
menus() { # LEAST MOST: how many pictures of the menu the panel got
    local n; n=$(sed -n 's/^frames .*, menu pictures \([0-9]*\),.*$/\1/p' "$T/log"); echo "menu pictures: ${n:-none}"
    [ "${n:-0}" -ge "$1" ] && [ "${n:-0}" -le "$2" ]
}
frames() { # LEAST MOST: how many the panel got in all
    local n; n=$(sed -n 's/^frames \([0-9]*\),.*/\1/p' "$T/log"); echo "frames: ${n:-none}"
    [ "${n:-0}" -ge "$1" ] && [ "${n:-0}" -le "$2" ]
}

check "the GPU's clock is held up and given back as it was" "$BIN/floor"
check "a larger picture keeps nothing old at the edges of what is drawn" "$BIN/render"
check "one guest owns the screen: its namespace, not another's, and Zygone's own anywhere" "$BIN/owner"
check "a takeover gives a container the screen with --zygone, or a bind where that cannot work" "$BIN/container"
check "the daemon, in a folder of its own, with screen processes and guests that misbehave" "$BIN/daemon" "$T/daemon"
check "a monitor's size, rate and place as Android 10, 15 and 17 write them, and what it is given back" "$BIN/monitor" "$T/monitor"
check "the phone's buttons, and a headset's that is pulled out" "$BIN/keys"
check "the menu's degree sign at every size, never a '?'" "$BIN/glyphs"
check "the menu's shapes, and its text from kept lines, are what measuring every pixel gives" "$BIN/shapes"
check "the menu's places on glasses of every shape; the menu and the keyboard drawn from what is kept are what a new draw gives; the keys pass what is off" "$BIN/kept"
check "auto-rotate: no flicker between two ways up, and nothing on a table" "$BIN/tilt"
check "Clawd's show, whole, on panels of every shape" "$BIN/show"
check "Android's crash recovery: a mitigation in the last hour stops a takeover, read as Android writes it" \
    sh -c 'javac -source 8 -target 8 -Xlint:-options -d "$1" java/zygone/Watchdog.java tests/WatchdogTest.java && java -cp "$1" WatchdogTest "$1"' - "$T"
check "the module's description: why the daemon did not start, not a warning before it" tests/test_module.sh "$T"

if "$BIN/virgl-server" gles check >"$T/gpu" 2>/dev/null; then
    check "the VirGL server, on $(cat "$T/gpu"), against clients that lie" python3 tests/test_virgl.py "$BIN/virgl-server"
else
    echo "skip  the VirGL server: no EGL here that works without a screen"
fi

server
check "Clawd runs" timeout 10 "$BIN/clawd" "$T/socket" 2
check "Clawd's picture" python3 tests/test_clawd.py "$T/image" $W $H
check "the server ends after the last window" ended

# Hidden he hears nothing, and his time runs out all the same: a takeover's splash has to end in the dark too.
HIDE=1 server
(sleep 1; kill -USR2 $SERVER) &
check "Clawd's time ends while he is hidden" timeout 10 "$BIN/clawd" "$T/socket" 2
check "the server ends after him" ended

# Turned, the panel is wider than tall, and the height decides his size.
TURN=90 server
check "Clawd on a panel turned 90" timeout 10 "$BIN/clawd" "$T/socket" 2
check "the server ends after him" ended

# Clawd draws as fast as it is told to. The panel says 90 Hz here, and its clock says otherwise.
VSYNC_MS=50 server
check "Clawd on a panel with a slow clock" timeout 10 "$BIN/clawd" "$T/socket" 2
ended; check "it got the clock's pace, not its own" frames 30 50
VSYNC_MS=0 server
check "Clawd on a panel whose clock stopped" timeout 10 "$BIN/clawd" "$T/socket" 2
ended; check "pictures still came, slowly" frames 10 30

server
"$BIN/clawd" "$T/socket" 60 "Starting Debian 13" >"$T/splash" 2>&1 & SPLASH=$!
sleep 1; cp "$T/image" "${SPLASH_IMAGE:-/dev/null}"
check "the splash's picture" python3 tests/test_splash.py "$T/image" $W $H
check "a window comes after the splash" timeout 10 "$BIN/clawd" "$T/socket" 2
check "the splash leaves by itself" timeout 1 tail --pid=$SPLASH -f /dev/null
check "the server ends after both" ended

DEVICE=1
server
python3 -c '
import struct, time
with open("'"$T/device"'", "wb", buffering=0) as f:
    while True:
        for d in 3, -3:
            f.write(b"".join(struct.pack("llHHi", 0, 0, *e) for e in ((2, 0, d), (2, 8, d), (2, 6, d), (0, 0, 0)))); time.sleep(0.002)
' 2>/dev/null & MOUSE=$!
check "hostile clients" timeout 60 "$BIN/hostile" "$T/socket"
check "Clawd still runs after them" timeout 10 "$BIN/clawd" "$T/socket" 1
check "the server ends cleanly" ended
kill $MOUSE
DIRECT=1 server
check "hostile clients, on a panel that shows the GPU's memory as layers" timeout 60 "$BIN/hostile" "$T/socket"
check "Clawd still runs after them there" timeout 10 "$BIN/clawd" "$T/socket" 1
check "the server ends cleanly after that" ended

server
check "copy in one client, paste in the other when it has the keyboard" timeout 20 "$BIN/clipboard" "$T/socket"
check "the server ends after them" ended

server
check "a scaled window: size, pixels, touch, mouse" timeout 20 "$BIN/scaled" "$T/socket" "$T/image" "$T/touch" "$T/device" $W $H
check "the server ends after it" ended
# As on a phone: the root side accepts each client and hands the server its connection.
BY_FD=1 server
check "the same, with each client handed over by its fd" timeout 20 "$BIN/scaled" "$T/socket" "$T/image" "$T/touch" "$T/device" $W $H
check "the server ends after it" ended
check "it came by fd, not through a socket of the server's" grep -q "^clients by fd [1-9]" "$T/log"

server
check "a window that comes at its own size is told the panel's again" timeout 20 "$BIN/scaled" "$T/socket" "$T/image" "$T/touch" "$T/device" $W $H small
check "the server ends after it" ended
server
check "a viewport: stretched, cropped, touched, and gone again" timeout 20 "$BIN/scaled" "$T/socket" "$T/image" "$T/touch" "$T/device" $W $H viewport
check "the server ends after it" ended
server
check "single pixels, stretched: one opaque, one see-through on it" timeout 20 "$BIN/scaled" "$T/socket" "$T/image" "$T/touch" "$T/device" $W $H pixel
check "the server ends after them" ended
VOLUME=1 server
check "the phone's own keys: a tap of each for the window, with no keyboard plugged in" timeout 30 "$BIN/scaled" "$T/socket" "$T/image" "$T/touch" "$T/device" $W $H volume
check "the server ends after it" ended
HIDE=1 server
check "Back to Android without a takeover: no frame, no touch, and both again after show" timeout 30 "$BIN/scaled" "$T/socket" "$T/image" "$T/touch" "$T/device" $W $H hidden $SERVER
check "the server ends after it" ended
MENU=1 TOP=40 server
check "the menu: Back to Android, and the camera's lines for the window" timeout 30 "$BIN/scaled" "$T/socket" "$T/image" "$T/touch" "$T/device" $W $H more 40
check "the server ends after it" ended
check "it asked for Android" grep -q "^leave$" "$T/log"
MENU=1 server
check "the menu: two taps on Brightness's plus that slide 40 times each, read at once" timeout 30 "$BIN/scaled" "$T/socket" "$T/image" "$T/touch" "$T/device" $W $H burst 0
check "the server ends after it" ended
check "they were drawn a few times, not 80" menus 1 8
check "and asked for 80 %, from 60" grep -q "^brightness 80$" "$T/log"
MENU=1 server
check "a window that draws under the menu's page: told each time, and its last picture is there after it" timeout 30 "$BIN/scaled" "$T/socket" "$T/image" "$T/touch" "$T/device" $W $H covered 0
check "the server ends after it" ended
check "of its 60 pictures a few were copied" frames 3 30
MENU=1 server
check "Zygone's keyboard: from the menu, the window above it, Shift, Ctrl, a held layer, Caps, Hide" timeout 30 "$BIN/scaled" "$T/socket" "$T/image" "$T/touch" "$T/device" $W $H keyboard
check "the server ends after it" ended
MENU=1 TURN=90 server
check "Zygone's keyboard on a panel turned 90" timeout 30 "$BIN/scaled" "$T/socket" "$T/image" "$T/touch" "$T/device" $W $H keyboard 90
check "the server ends after it" ended
MENU=1 PRESSURE=1 server
check "a touchscreen that opens every slot on a tap: one finger, and the menu's keys work" timeout 30 "$BIN/scaled" "$T/socket" "$T/image" "$T/touch" "$T/device" $W $H ghost
check "the server ends after it" ended
MONITOR=1 MENU=1 server
check "the menu with a monitor plugged in: Move sends the desktop there, a mouse types on Zygone's keyboard, and Move brings it back" timeout 30 "$BIN/scaled" "$T/socket" "$T/image" "$T/touch" "$T/device" $W $H move
check "the server ends after it" ended
check "both were asked for, once each" sh -c 'test "$(grep "^moved" "$1")" = "moved to the monitor
moved to the phone"' - "$T/log"
MENU=1 TOUCHPAD=1 PAD=$T/pad server
check "the menu in touchpad mode: the touchscreen's mouse passes behind it and goes on after a click there, and a real mouse and touchpad use it" timeout 40 "$BIN/scaled" "$T/socket" "$T/image" "$T/touch" "$T/device" $W $H behind "$T/pad"
check "the server ends after it" ended
MENU=1 server
check "the menu on the phone: its handle, a tap, Zoom, the desktop behind it, Close, by a finger and a mouse, and the window hears none of it" timeout 30 "$BIN/scaled" "$T/socket" "$T/image" "$T/touch" "$T/device" $W $H menu
check "the server ends after it" ended
MENU=1 MONITOR=on server
check "the menu on a monitor: its handle, a tap, Zoom, the desktop behind it, Close, by a finger and a mouse, and the window hears none of it" timeout 30 "$BIN/scaled" "$T/socket" "$T/image" "$T/touch" "$T/device" $W $H menu monitor
check "the server ends after it" ended
check "the way back need not be said again, which is kept once" sh -c 'test "$(grep "^hinted" "$1")" = "hinted 1"' - "$T/log"
server
check "damage that reaches outside the window and leaves part of it out: all of it is drawn" timeout 20 "$BIN/scaled" "$T/socket" "$T/image" "$T/touch" "$T/device" $W $H liar
check "the server ends after it" ended
for view in "0 100" "90 100" "180 100" "270 100" "0 150" "90 75"; do
    set -- $view
    TURN=$1 ZOOM=$2 server
    check "turned $1, zoomed $2%: the size told, and where a finger lands" timeout 20 "$BIN/scaled" "$T/socket" "$T/image" "$T/touch" "$T/device" $W $H turned $1 $2
    check "the server ends after it" ended
done
# On the glass, which is where a zoomed desktop was blurred.
for zoom in 75 100 150 175 200 300; do
    GLASS=1 ZOOM=$zoom server
    check "zoomed $zoom%: a window that draws at the scale it is told is sharp" timeout 30 "$BIN/scaled" "$T/socket" "$T/image" "$T/touch" "$T/device" $W $H sharp $zoom
    check "the server ends after it" ended
    [ $zoom -le 100 ] || check "and the log says who asked for the scale" sh -c "grep -q 'scale $zoom%: the desktop is told' '$T/log' && grep -q 'scale $zoom%: the desktop does not ask' '$T/log'"
    [ $zoom -le 100 ] || check "and our pictures were as large as the glass only for the one who asked" sh -c "[ \"\$(grep '^pictures at' '$T/log' | tr '\n' ' ')\" = 'pictures at $zoom% pictures at 100% ' ]"
done
NO_DENSE=1 GLASS=1 ZOOM=200 server
check "no memory for pictures as large as the glass: stretched, not sharp" sh -c "! timeout 30 '$BIN/scaled' '$T/socket' '$T/image' '$T/touch' '$T/device' $W $H sharp 200"
check "the server lives on, and ends after it" ended
check "it said so, and did not ask for them with every frame" sh -c "[ \$(grep -c 'no memory for pictures' '$T/log') = 1 ]"
TURN_TO=90 server
check "Clawd fills the panel again when it turns under him" sh -c "timeout 10 '$BIN/clawd' '$T/socket' 2 | grep -q '^${H}x$W, '"
check "the server ends after it" ended
TURN_TO=90 server
check "the panel turns under a window: the new size is told" timeout 30 "$BIN/scaled" "$T/socket" "$T/image" "$T/touch" "$T/device" $W $H turning
check "the server ends after it" ended

# A desktop that restarts: the new one connects while the old one's grace runs, and shows a window later.
server
check "a window, and then none" timeout 10 "$BIN/clawd" "$T/socket" 1
sleep 1
check "the next desktop connects in the grace and shows a window after it" timeout 20 "$BIN/scaled" "$T/socket" "$T/image" "$T/touch" "$T/device" $W $H late
check "the server ends after it" ended

server
check "a desktop that leaves with a picture on its way: the last one stays, no black" timeout 20 "$BIN/scaled" "$T/socket" "$T/image" "$T/touch" "$T/device" $W $H gone
check "the server ends after it" ended

TOUCHPAD=1 server
check "the touchscreen as a touchpad: move, click, scroll, drag, and back" timeout 30 "$BIN/scaled" "$T/socket" "$T/image" "$T/touch" "$T/device" $W $H pad $SERVER
check "the server ends after it" ended

DEVICE= PAD=$T/pad CONTROL=$T/control server
check "a real touchpad: the same gestures, its button, and the touchscreen stays one" timeout 30 "$BIN/scaled" "$T/socket" "$T/image" "$T/touch" "$T/pad" $W $H hwpad "$T/control"
check "the server ends after it" ended

# The handle's picture and the size it is handed over with once were a row apart here: ASan sees that.
MENU=1 ZOOM=90 server
check "Zygone's handle at a zoom of 90" timeout 10 "$BIN/clawd" "$T/socket" 1
check "the server ends after it" ended

DEVICE= MENU=1 PEN=$T/pen server
check "a pen: over the glass, its tip and buttons, the hand that holds it, and Zygone's menu and keys" timeout 40 "$BIN/scaled" "$T/socket" "$T/image" "$T/touch" "$T/pen" $W $H pen
check "the server ends after it" ended
for view in "90 100" "180 150" "270 75"; do
    set -- $view
    DEVICE= PEN=$T/pen TURN=$1 ZOOM=$2 server
    check "a pen on a panel turned $1, zoomed $2%" timeout 20 "$BIN/scaled" "$T/socket" "$T/image" "$T/touch" "$T/pen" $W $H pen $1 $2
    check "the server ends after it" ended
done

DEVICE= PEN=$T/pen TOP=40 server
check "a pen on a panel with a camera: below its lines, and no click beside it" timeout 20 "$BIN/scaled" "$T/socket" "$T/image" "$T/touch" "$T/pen" $W $H pen 0 100 40
check "the server ends after it" ended

# The guest's control pipe. What is not a setting, however it comes, changes nothing: a rotation or another
# mouse speed would break the touchpad's test after it.
CONTROL=$T/control server
check "garbage in the control pipe, and 'touchpad on' in two parts" timeout 10 python3 -c '
import sys, time
with open(sys.argv[1], "wb", buffering=0) as pipe:
    for line in (b"rotate 45", b"rotate 900", b"rotate -90", b"rotate 90 ", b"rotate 90\r", b"ROTATE 90",
                 b"rotate 90\0", b"mouse 1000\0x", b"mouse 5", b"mouse 99999999999", b"mouse 0x99",
                 b"scale 5000", b"scale 10", b"scale", b"touchpad maybe", b"\xff\xfe\x00\x01\x7f",
                 b"x" * 1048576 + b"rotate 90", b"mouse 1000" + b" " * 1048576):
        pipe.write(line + b"\n")
    pipe.write(b"touch")
    time.sleep(0.3)
    pipe.write(b"pad on\nrotate 90") # the last without its newline: never a setting
' "$T/control"
check "the touchscreen as a touchpad, from the pipe" timeout 30 "$BIN/scaled" "$T/socket" "$T/image" "$T/touch" "$T/device" $W $H pad
check "the server ends after it" ended
CONTROL=$T/control server
(sleep 0.5; echo "rotate 90" >"$T/control") &
check "'rotate 90' in the control pipe turns the panel under a window" timeout 30 "$BIN/scaled" "$T/socket" "$T/image" "$T/touch" "$T/device" $W $H turning
check "the server ends after it" ended
CONTROL=$T/control server
check "a flood in the control pipe: few of its 20001 settings are asked for, the last among them" sh -c '
    yes "brightness 50" | head -n 20000 >"$1"; echo "brightness 70" >"$1"; sleep 1
    [ $(grep -c "^brightness" "$2") -lt 100 ] && [ "$(grep "^brightness" "$2" | tail -n 1)" = "brightness 70" ]' _ "$T/control" "$T/log"
check "Clawd still runs after it" timeout 10 "$BIN/clawd" "$T/socket" 1
check "the server ends after him" ended

if [ -w /dev/udmabuf ]; then
    server
    check "the same from a dma-buf, as a GPU draws it" timeout 20 "$BIN/scaled" "$T/socket" "$T/image" "$T/touch" "$T/device" $W $H dmabuf
    check "the server ends after the dma-buf" ended
    DIRECT=1 server
    check "dma-bufs without a copy, and never drawn into on screen" timeout 30 "$BIN/scaled" "$T/socket" "$T/image" "$T/touch" "$T/device" $W $H direct
    check "the server ends after those" ended
    check "they really were not copied" grep -q "without a copy 2[0-9]" "$T/log"
    BY_FD=1 DIRECT=1 server
    check "the same, the client handed over by its fd" timeout 30 "$BIN/scaled" "$T/socket" "$T/image" "$T/touch" "$T/device" $W $H direct
    check "the server ends after those" ended
    check "not copied either, and it came by fd" sh -c 'grep -q "without a copy 2[0-9]" "$1" && grep -q "^clients by fd [1-9]" "$1"' _ "$T/log"
    DIRECT=1 RELEASE_MS=100 server
    check "four buffers, and a panel that gives them back late" timeout 30 "$BIN/scaled" "$T/socket" "$T/image" "$T/touch" "$T/device" $W $H four
    check "the server ends after them" ended
    DIRECT=1 server
    check "something on top: back to copying" timeout 30 "$BIN/scaled" "$T/socket" "$T/image" "$T/touch" "$T/device" $W $H dmabuf
    check "the server ends after that" ended
    check "and the log says why it copies" grep -q "the desktop is copied:" "$T/log"
    DIRECT=1 server
    check "a viewport on a dma-buf: copied unless it changes nothing" timeout 30 "$BIN/scaled" "$T/socket" "$T/image" "$T/touch" "$T/device" $W $H viewport dmabuf
    check "the server ends after it" ended
    check "the one that changed nothing went without a copy" grep -q "without a copy [1-9]" "$T/log"
    GLASS=1 ZOOM=175 DIRECT=1 server
    check "zoomed 175%, a dma-buf at the scale it is told: sharp" timeout 30 "$BIN/scaled" "$T/socket" "$T/image" "$T/touch" "$T/device" $W $H sharp 175 dmabuf
    check "the server ends after it" ended
    check "and it went without a copy" grep -q "without a copy [1-9]" "$T/log"
    GLASS=1 ZOOM=200 DIRECT=1 CONTROL=$T/control server
    check "zoomed 200%, cursors at the scale it is told, then no zoom" timeout 30 "$BIN/scaled" "$T/socket" "$T/image" "$T/touch" "$T/device" $W $H sharp 200 dmabuf "$T/control"
    check "the server ends after it" ended
    check "a large one was not cut off, a small one sharp, and drawn again for the zoom" sh -c "[ \"\$(grep '^cursor' '$T/log' | uniq | tr '\n' ' ')\" = 'cursor 400x400 cursor 48x48 cursor 24x24 ' ]"
    DIRECT=1 server
    check "ARGB8888 dma-bufs on the window, as KWin 6.6+ draws them" env ARGB=1 timeout 30 "$BIN/scaled" "$T/socket" "$T/image" "$T/touch" "$T/device" $W $H direct
    check "the server ends after those" ended
    check "they went without a copy too: nothing is under them" grep -q "without a copy 2[0-9]" "$T/log"
    MENU=1 DIRECT=1 server
    check "Zygone's keyboard up: a dma-buf window over an shm one" timeout 30 "$BIN/scaled" "$T/socket" "$T/image" "$T/touch" "$T/device" $W $H under
    check "the server ends after them" ended
    check "the top one went without a copy: it covers all above the keyboard" grep -q "without a copy [1-9]" "$T/log"
    check "and the one under it was not sent" sh -c '! grep -q "surface 1 of 2 .* in shared memory" "$1"' _ "$T/log"
    MENU=1 DIRECT=1 server
    check "the same, the shm one reaching under the keyboard" timeout 30 "$BIN/scaled" "$T/socket" "$T/image" "$T/touch" "$T/device" $W $H under tall
    check "the server ends after them" ended
    check "it shows through the keyboard, so it is sent" grep -q "surface 1 of 2 .* in shared memory" "$T/log"
    DIRECT=1 server
    check "KWin 6.6+'s layout: ARGB8888 on a subsurface over a black pixel" env ARGB=1 DIRECT=1 timeout 30 "$BIN/scaled" "$T/socket" "$T/image" "$T/touch" "$T/device" $W $H kwin
    check "the server ends after it" ended
    check "it went without a copy: black is all that is under it" grep -q "without a copy [1-9]" "$T/log"
    check "and the log says why" grep -q "shown as it is: ARGB8888 over black" "$T/log"
    server
    check "the same copied: rows as they are, half alpha as its colour on black" env ARGB=1 timeout 30 "$BIN/scaled" "$T/socket" "$T/image" "$T/touch" "$T/device" $W $H kwin
    check "the server ends after that" ended
    DIRECT=1 server
    check "KWin 6.8's overlay above its picture, and then without it" env ARGB=1 timeout 30 "$BIN/scaled" "$T/socket" "$T/image" "$T/touch" "$T/device" $W $H kwin overlay
    check "the server ends after that" ended
    check "the two went to the panel as layers, not copied" grep -q "stacked [1-9]" "$T/log"
    check "and the log says so" grep -q "the desktop is shown as 2 layers" "$T/log"
    DIRECT=1 server
    check "a small window on top, stretched and off the corner, as glmark2 in KWin 6.8" env ARGB=1 timeout 30 "$BIN/scaled" "$T/socket" "$T/image" "$T/touch" "$T/device" $W $H kwin window
    check "the server ends after that" ended
    check "it went as a layer too" grep -q "stacked [1-9]" "$T/log"
    DIRECT=1 GPU=1 RELEASE_MS=200 READ_MS=4 server
    check "KWin's overlay drawn into RGBA by the panel's GPU first, as a phone does" env ARGB=1 timeout 30 "$BIN/scaled" "$T/socket" "$T/image" "$T/touch" "$T/device" $W $H kwin overlay
    check "the server ends after that" ended
    check "its alpha went through the GPU, not to the composer as BGRA" grep -q "copied by the GPU [1-9]" "$T/log"
    check "and the log says so" grep -q "drawn by our GPU into RGBA_8888 first" "$T/log"
    LAYERS=1 DIRECT=1 server
    check "a panel that takes one layer: the overlay copied, pixel for pixel" env ARGB=1 timeout 30 "$BIN/scaled" "$T/socket" "$T/image" "$T/touch" "$T/device" $W $H kwin overlay
    check "the server ends after that" ended
    check "and the log says why it is copied" grep -q "the panel did not take 2 surfaces" "$T/log"
    server
    check "the window copied by a panel that shows no GPU memory, pixel for pixel" env ARGB=1 timeout 30 "$BIN/scaled" "$T/socket" "$T/image" "$T/touch" "$T/device" $W $H kwin window
    check "the server ends after that" ended
    FENCE_MS=600 server
    check "a GPU that takes 600 ms and tells it by a fence of its own: copied again when it is done" timeout 20 "$BIN/ahead" "$T/socket" "$T/image" $W $H late
    check "the server ends after that" ended
    if [ -w /sys/kernel/debug/sync/sw_sync ]; then
        server
        check "a GPU that never finishes, copied: the server answers, and shows it as it is" timeout 30 "$BIN/ahead" "$T/socket" "$T/image" $W $H stuck
        check "the server ends after that" ended
        DIRECT=1 server
        check "the same on a panel that shows the GPU's memory" timeout 30 "$BIN/ahead" "$T/socket" "$T/image" $W $H stuck
        check "the server ends after that" ended
        check "it was copied: the panel's driver may wait for that fence too" grep -q "^frames [1-9]" "$T/log"
    else
        echo "skip  a GPU's fences, sw_sync is not here (root, CONFIG_SW_SYNC, debugfs)"
    fi
else
    echo "skip  dma-bufs, /dev/udmabuf is not here"
fi

if command -v Xwayland >/dev/null; then
    DEVICE=1 TOP=96 SPEED=50; export TOP SPEED
    # A window told the panel's size, and a fixed size shown through a viewport.
    for options in "-shm" "-fullscreen -geometry ${W}x$H -shm"; do
        server
        for n in $(seq 70 99); do [ -e /tmp/.X11-unix/X$n ] || break; done
        WAYLAND_DISPLAY=$T/socket Xwayland :$n $options >"$T/xwayland" 2>&1 & XWAYLAND=$!
        for _ in $(seq 50); do [ -S /tmp/.X11-unix/X$n ] && break; sleep 0.1; done
        sleep 0.5
        check "stock Xwayland $options: picture, touch below a notch, keyboard, mouse" python3 tests/test_x11.py :$n "$T/image" "$T/touch" $W $H "$T/device" $TOP
        check "and it said nothing about viewports" not_in "$T/xwayland" viewport
        [ $FAILED = 0 ] || sed 's/^/      /' "$T/xwayland"
        kill $XWAYLAND
        check "the server ends after Xwayland" ended
    done
else
    echo "skip  Xwayland is not installed"
fi
exit $FAILED
