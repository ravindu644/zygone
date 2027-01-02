#!/usr/bin/env python3
# Copyright (C) 2026 ravindu644 <droidcasts@protonmail.com>
# SPDX-License-Identifier: GPL-3.0-or-later
"""Writes the fuzzers' first inputs: what real clients and hostile.c do, and
what real devices say. usage: seeds.py FUZZERS DIRECTORY"""
import os
import struct
import subprocess
import sys

STEPS = ("ANY WINDOW DRAW SUBSURFACE POPUP CURSOR SEAT BUFFER COMMIT LEAVES CUTS "
         "DEAF BYTES LATER REFRESH RELEASE GPU FINGER FINGERS PEN MICE KEY PLUG "
         "ZYGONE LINE NOMEMORY").split()
fuzzers, folder = sys.argv[1:]
fuzzer = os.path.join(fuzzers, "wayland")
names = subprocess.run([fuzzer], env={"FUZZ_LIST": "1"}, check=True,
                       capture_output=True, text=True).stdout.split()

SHM, SEALED, SHORT, GPU, PIXEL = 0, 2, 3, 4, 7
FRESH, DEAD, NONE = 0xc0, 0xe8, 0xf8
DOWN, MOVE, UP = 1, 0, 2


def step(what, *args, who=0, quiet=False):
    return bytes([0x60 + STEPS.index(what), who | quiet << 7]
                 + (list(args) + [0] * 10)[:10])


def ask(name, on=0, *args, who=0, quiet=False):
    return bytes([0, who | quiet << 7, names.index(name), on]
                 + (list(args) + [0] * 8)[:8])


def draw(kind=SHM, size=0, opaque=1, more=0, offset=0, how=0, does=1 | 4 | 8,
         old=0, on=0, last=0):
    return [kind, size, opaque, more, offset, how, does, old, on, last]


def finger(slot, what, x, y, more=0, spread=0, flags=4 | 64):
    return step("FINGER", slot, what | flags, slot + 5, more, x, y, spread)


def world(size=1, can=0, panel=0, view=0, versions=0, clients=1):
    return bytes([size, can, panel, view, 60, 130, versions, clients - 1])


FRAMES = (step("REFRESH") + step("RELEASE") + step("GPU")) * 2
START = step("SEAT") + step("WINDOW", *draw()) + FRAMES
GPU_START = step("SEAT") + step("WINDOW", *draw(GPU)) + FRAMES
TAP = finger(0, DOWN, 80, 90) + finger(0, MOVE, 90, 99) + finger(0, UP, 90, 99)
HELD = finger(0, DOWN, 80, 90) + step("LATER", 13) + finger(0, UP, 80, 90)

seeds = {
    "window": world() + START + TAP + step("DRAW", *draw(does=15)) + FRAMES,
    "hidden": world() + START + step("ZYGONE", 4) + step("DRAW", *draw())
    + step("ZYGONE", 0) + FRAMES + step("ZYGONE", 2) + step("ZYGONE", 3),
    "turned": world() + START + b"".join(
        step("ZYGONE", 7, i) + FRAMES + step("ZYGONE", 8, 100)
        + step("DRAW", *draw(more=0x80)) + FRAMES for i in range(4)),
    "lines": world() + START + b"".join(step("LINE", i) + FRAMES
                                        for i in range(8)),
    "popups": world() + START + step("POPUP", *draw(size=0x66, last=0x55))
    + step("POPUP", *draw(size=0x77, offset=0x80, last=0x18)) + TAP
    + ask("xdg_popup.reposition", 0, 0, 5) + ask("xdg_popup.destroy")
    + ask("xdg_surface.destroy", 1) + ask("wl_surface.destroy", 2) + FRAMES,
    "subsurfaces": world() + START
    + step("SUBSURFACE", *draw(size=0x66, opaque=0, last=0x74))
    + step("SUBSURFACE", *draw(size=0x77, opaque=0, on=1, last=0x64))
    + ask("wl_subsurface.place_below", 0, 2)
    + ask("wl_subsurface.set_position", 0, 9, 9)
    + step("DRAW", *draw(size=0x66, opaque=0)) + ask("wl_surface.commit", 2)
    + ask("wl_subsurface.set_desync") + FRAMES + ask("wl_surface.destroy", 0)
    + ask("wl_subsurface.destroy", 0) + FRAMES,
    "viewport": world(view=4) + START
    + ask("wp_viewporter.get_viewport", 0, 0)
    + ask("wp_viewport.set_source", 0, 1, 2, 20, 30)
    + ask("wp_viewport.set_destination", 0, 72, 100)
    + step("DRAW", *draw(does=15)) + FRAMES
    + ask("wp_viewport.set_source", 0, 0xc1, 0xc2, 5, 5)
    + step("DRAW", *draw(opaque=0)) + FRAMES
    + ask("wp_viewport.destroy") + step("DRAW", *draw()) + FRAMES
    + ask("wp_fractional_scale_manager_v1.get_fractional_scale", 0, 0)
    + step("DRAW", *draw(more=0x80)) + FRAMES,
    "gpu": world() + GPU_START + step("DRAW", *draw(GPU, how=2)) + FRAMES
    + step("DRAW", *draw(GPU)) * 5 + FRAMES * 2,
    "gpu stack": world(can=4) + GPU_START
    + step("SUBSURFACE", *draw(GPU, 0x66, 0, offset=0x80, last=0x74))
    + step("SUBSURFACE", *draw(GPU, 0x77, 0, offset=0x80, on=1)) + FRAMES
    + step("DRAW", *draw(GPU, 0x66, 0)) + FRAMES
    + step("DRAW", *draw(PIXEL, on=2)) + FRAMES
    + step("DRAW", *draw(GPU, on=2)) + FRAMES,
    "gpu deep": world() + GPU_START + b"".join(
        step("SUBSURFACE", *draw(GPU, 0x66, i & 1, offset=0x80, on=i))
        for i in range(9)) + FRAMES
    + ask("wl_surface.destroy", 0) * 3 + FRAMES,
    "gpu cursor": world(panel=0) + GPU_START + step("PLUG", 0, 0, 9, 9)
    + step("MICE", 0, 0, 0, 0, 5, 5) + step("SEAT")
    + step("CURSOR", *draw(GPU, 0x66, 0, last=0x73))
    + step("MICE", 1, 0, 0, 0, 5, 5, 64) + step("MICE", 0, 0, 0, 0, 200, 5)
    + step("CURSOR", *draw(SHM, 0x66, 0, last=0x73)) + FRAMES,
    "kgsl": world(can=1) + GPU_START + step("DRAW", *draw(GPU)) + FRAMES
    + step("DRAW", *draw(GPU, opaque=0)) + step("DRAW", *draw(SHM)) + FRAMES,
    "any fence": world(can=8) + GPU_START + step("DRAW", *draw(GPU)) * 2
    + FRAMES,
    "no gpu": world(can=0x40) + START + step("DRAW", *draw(SEALED)) + FRAMES,
    "single pixels": world(can=0) + step("WINDOW", *draw(PIXEL))
    + ask("wp_viewporter.get_viewport", 0, 0)
    + ask("wp_viewport.set_destination", 0, 72, 127)
    + ask("wl_surface.commit") + step("SUBSURFACE", *draw(GPU, 0, 0))
    + FRAMES + step("DRAW", *draw(PIXEL, 0xff, 0)) + FRAMES,
    "asks for a dma-buf": world() + START + step("BUFFER", *draw(GPU, how=4))
    + step("DRAW", *draw(old=1)) + step("BUFFER", *draw(GPU, how=5)) + FRAMES
    + ask("zwp_linux_dmabuf_v1.get_default_feedback")
    + ask("zwp_linux_dmabuf_v1.get_surface_feedback")
    + ask("zwp_linux_buffer_params_v1.add", FRESH, 13, 0, 0, 64)
    + ask("zwp_linux_buffer_params_v1.create", 0, 16, 16, 151, 0),
    "cut short": world() + START + step("CUTS", 0, 9) + FRAMES
    + step("DRAW", *draw(SHORT)) + FRAMES,
    "clipboard": world(clients=2) + START + step("SEAT", who=1)
    + step("WINDOW", *draw(), who=1)
    + ask("wl_data_source.offer", FRESH, 0, who=1)
    + ask("wl_data_source.offer", 0, 7, who=1)
    + ask("wl_data_device.set_selection", 0, 0, who=1)
    + ask("xdg_toplevel.destroy", 0, who=1)
    + ask("wl_data_offer.receive", 0, 0, 9) + ask("wl_data_offer.accept")
    + ask("wl_data_source.offer", FRESH, 0)
    + ask("wl_data_device.set_selection", 0, 0) + step("LEAVES", 0, who=1)
    + ask("wl_data_offer.destroy") + ask("wl_data_source.destroy")
    + ask("wl_data_device.start_drag", 0, FRESH, 0, 0xe0),
    "mouse": world() + step("PLUG", 0) + START + step("MICE", 0, 0, 0, 0, 5, 5)
    + step("MICE", 1, 0, 0, 0, 250, 9) + step("MICE", 0, 0, 0, 1, 0, 0, 64)
    + ask("wl_pointer.set_cursor", 0, 0, FRESH, 3, 3) + step("PLUG", 0),
    "constraints": world() + step("PLUG", 0) + START
    + ask("zwp_pointer_constraints_v1.lock_pointer", 0, 0, 0, 0xe0, 1)
    + ask("zwp_locked_pointer_v1.set_cursor_position_hint", 0, 4, 4)
    + ask("zwp_locked_pointer_v1.destroy")
    + ask("zwp_pointer_constraints_v1.confine_pointer", 0, 0, 0, 0, 2)
    + ask("wl_surface.destroy") + ask("zwp_confined_pointer_v1.destroy"),
    "keyboard": world() + START + step("PLUG", 3, 0, 0, 0, 0, 0, 1)
    + step("KEY", 1, 10) + step("KEY", 1, 14) + step("ZYGONE", 10, 1)
    + step("KEY", 0, 10) + step("WINDOW", *draw()) + step("PLUG", 3),
    "pad": world() + step("PLUG", 1, 0, 60, 60, 70, 70, 1) + START
    + step("FINGERS", 0, 1, 5, 0, 90, 90) + step("SEAT") + b"".join(
        step("FINGERS", 0, 0, 5, 0, 90 + 9 * i, 90) + step("LATER", 3)
        for i in range(6)) + step("FINGERS", 0, 2)
    + b"".join(step("FINGERS", 0, 1, 5 + n, n, 50, 90, 60) + b"".join(
        step("FINGERS", 0, 0, 5 + n, n, 60 + 9 * i, 90, 60 + 9 * i * (n & 1))
        + step("LATER", 5) for i in range(9))
        + step("FINGERS", 0, 2, 0, n) + step("LATER", 8) for n in (1, 2, 3)),
    "touchpad": world(panel=32) + START + step("SEAT") + TAP + step("LATER", 0)
    + TAP + step("LATER", 9)
    + finger(0, DOWN, 40, 60, 1, 60) + step("LATER", 1)
    + finger(0, UP, 40, 60, 1, 60) + step("LATER", 11)
    + finger(0, DOWN, 40, 60, 3, 60) + finger(0, UP, 40, 60, 3, 60) + TAP,
    "pen": world() + START + step("PLUG", 2, 0, 255, 255)
    + step("PEN", 1, 0, 0, 0, 100, 100) + step("PEN", 3, 0, 0, 0, 99, 99)
    + step("PEN", 7, 0, 0, 2, 110, 99) + step("PEN", 1, 0, 0, 2, 110, 99)
    + step("PEN", 0) + step("LATER", 13) + TAP + step("PLUG", 2),
    "menu": world(7, panel=22) + START + finger(0, DOWN, 252, 170)
    + finger(0, UP, 252, 170) + b"".join(
        finger(0, DOWN, x, 239) + finger(0, UP, x, 239) + b"".join(
            finger(0, DOWN, side, y) + finger(0, UP, side, y)
            for y in (48, 66, 82, 100) for side in (33, 110, 222))
        + finger(0, DOWN, 128, 190) + finger(0, UP, 128, 190)
        for x in (80, 127, 175, 222, 33))
    + finger(0, DOWN, 100, 185) + finger(0, MOVE, 100, 150)
    + finger(0, UP, 100, 150),
    "handle": world(7, panel=16) + START + finger(0, DOWN, 252, 170) + step("LATER", 12)
    + finger(0, MOVE, 100, 90) + finger(0, MOVE, 9, 80) + finger(0, UP, 9, 70)
    + step("LATER", 15),
    "typing": world(7, panel=16) + START + finger(0, DOWN, 252, 170)
    + finger(0, UP, 252, 170) + finger(0, DOWN, 215, 146)
    + finger(0, UP, 215, 146) + finger(0, DOWN, 100, 170)
    + finger(0, UP, 100, 170) + b"".join(
        finger(i & 1, DOWN, x, y) + finger(i & 1, UP, x, y)
        for i, (x, y) in enumerate((x, y) for y in (180, 195, 210, 225, 245)
                                   for x in (10, 40, 130, 240)))
    + step("ZYGONE", 7, 1) + step("DRAW", *draw()) + FRAMES,
    "hangs up": world(clients=3) + START + step("WINDOW", *draw(GPU), who=1)
    + step("WINDOW", *draw(), who=2) + FRAMES + step("LEAVES", 0, who=1)
    + FRAMES + step("LEAVES", 0) + step("LATER", 14) + FRAMES,
    "old client": world(versions=0xff) + step("WINDOW", *draw(last=3))
    + step("SEAT") + TAP + step("DRAW", *draw(last=4)) + FRAMES,
    "deaf": world() + START + step("DEAF", 1) + (TAP + step("KEY", 1, 5)) * 9
    + step("DEAF", 0),
    "no clock": world(can=0x80) + START + (step("DRAW", *draw())
                                           + step("LATER", 7)) * 3,
    "input region": world() + START + ask("wl_region.add", FRESH, 0, 0, 40, 99)
    + ask("wl_region.subtract", 0, 5, 5, 9, 9)
    + ask("wl_surface.set_input_region", 0, 0) + ask("wl_surface.commit") + TAP
    + step("ZYGONE", 14, 1) + TAP,
    "wrong stride": world() + START
    + ask("wl_shm.create_pool", 0, 3, 127) + ask("wl_shm_pool.create_buffer", 0,
                                                 0, 32, 1, 32, 1)
    + ask("wl_surface.attach", 0, 0) + FRAMES,
    "wrong format": world() + START
    + ask("zwp_linux_buffer_params_v1.add", FRESH, 13, 0, 0, 64)
    + ask("zwp_linux_buffer_params_v1.create_immed", 0, 16, 16, 9),
    "wrong size": world() + START
    + ask("zwp_linux_buffer_params_v1.add", FRESH, 13, 0, 0, 64)
    + ask("zwp_linux_buffer_params_v1.create_immed", 0, 0, 16, 151),
    "wrong bounds": world() + START
    + ask("zwp_linux_buffer_params_v1.add", FRESH, 13, 0, 0, 64)
    + ask("zwp_linux_buffer_params_v1.create_immed", 0, 16, 127, 151),
    "finish": world() + START + ask("wl_data_source.offer", FRESH, 0)
    + ask("wl_data_device.set_selection", 0, 0) + ask("wl_data_offer.finish"),
    "set actions": world() + START + ask("wl_data_source.offer", FRESH, 0)
    + ask("wl_data_device.set_selection", 0, 0)
    + ask("wl_data_offer.set_actions", 0, 1, 1),
    "drag source": world() + START
    + ask("wl_data_source.set_actions", FRESH, 1)
    + ask("wl_data_device.set_selection", 0, 0),
    "brightness": world(7, panel=16) + START + finger(0, DOWN, 252, 170)
    + finger(0, UP, 252, 170) + finger(0, DOWN, 215, 146)
    + finger(0, UP, 215, 146) + finger(0, DOWN, 100, 185)
    + finger(0, MOVE, 100, 80) + finger(0, UP, 100, 80) + b"".join(
        finger(0, DOWN, x, y) + finger(0, UP, x, y)
        for x in (150, 160, 220) for y in (165, 172, 180, 186)),
    "no memory": world() + START + b"".join(
        step("NOMEMORY", i) + step("WINDOW", *draw(GPU if i % 2 else SHM))
        + step("SUBSURFACE", *draw(opaque=0)) for i in range(9)) + FRAMES,
    "bytes": world() + START + step("BYTES", 1, 0, 0, 0, 0, 0, 8, 0, 8)
    + step("BYTES", 3, 0, 0, 0, 1, 0, 12, 0, 8, 1),
}
# Each request once, on what fits it.
every = [ask(name, 0, *[9] * 8) for name in names]
for i in range(0, len(every), 8):
    seeds["every %d" % i] = world() + step("PLUG", 0) + START + b"".join(
        every[i:i + 8]) + FRAMES


def save(kind, seeds):
    os.makedirs(os.path.join(folder, kind), exist_ok=True)
    for name, seed in seeds.items():
        path = os.path.join(folder, kind, name.replace(" ", "-"))
        with open(path, "wb") as file:
            file.write(seed)


save("wayland", seeds)
# The same clients, as the bytes they send.
os.makedirs(os.path.join(folder, "bytes"), exist_ok=True)
for name in os.listdir(os.path.join(folder, "wayland")):
    subprocess.run([fuzzer, "-handle_bus=0",
                    os.path.join(folder, "wayland", name)], check=True,
                   env={"FUZZ_WIRE": os.path.join(folder, "bytes", name),
                        "ASAN_OPTIONS": "handle_sigbus=0"},
                   stderr=subprocess.DEVNULL)

LINES = (b"touchpad on\n", b"touchpad off\n", b"mouse 10\n", b"mouse 1000\n",
         b"rotate 90\n", b"rotate 45\n", b"scale 300\n", b"brightness 100\n",
         b"cutout on\n", b"cutout off\n", b"refresh 144\n", b"scale 00300\n", b"\0\n", b"\n")
every = b"".join(LINES)
save("settings", {
    "one by one": b"".join(bytes([len(line)]) + line for line in LINES),
    "byte by byte": b"".join(bytes([1, b]) for b in every),
    "at once": bytes([len(every)]) + every})

# What input.c's codes[] have where.
(SLOT, ID, X, Y, PRESSURE, SYN, DROPPED, LEFT, RIGHT, _, AX, AY, TOOL, _, TIP,
 STYLUS, _, DX, DY, WHEEL, _, CAPS, SHIFT, A) = range(24)


def event(device, what, value=0):
    # an odd first byte waits for the next: a packet is read whole
    first = device if device % 2 and what != SYN else device + 5
    first = first if (first % 2 == 1) != (what == SYN) else first + 5
    return struct.pack("<BBBBi", first, what, 0, 0, value)


def fingers(device, steps, count=1, scale=1):
    out = b""
    for i in range(count):
        out += event(device, SLOT, i) + event(device, ID, 40 + i)
        out += event(device, PRESSURE, 9)
        out += event(device, X, 300 * scale + 90 * i) + event(device, Y, 900)
    out += event(device, SYN)
    for step in range(steps):
        for i in range(count):
            out += event(device, SLOT, i)
            out += event(device, X, 300 * scale + 90 * i + 20 * step)
        out += event(device, SYN) + bytes([200, 9, 0, 0, 0, 0, 0, 0])
    for i in range(count):
        out += event(device, SLOT, i) + event(device, ID, -1)
    return out + event(device, SYN)


LATER = bytes([200, 150, 0, 0, 0, 0, 0, 0])
PAD, PEN, KEYS = (bytes([215, n, 0, 60, 60, 70, 70, 3]) for n in (1, 2, 3))
save("input", {
    "tap": world() + fingers(0, 0) + LATER + fingers(0, 9, 2) + fingers(0, 3, 9),
    "touchpad": world(panel=32) + b"".join(
        fingers(0, steps, count) + LATER
        for steps in (0, 9) for count in (1, 2, 3, 4)),
    "menu": world(7, panel=16) + fingers(0, 0, 1, 3) + LATER
    + fingers(0, 9, 1, 3),
    "mouse": world() + event(1, DX, 5) + event(1, DY, -5) + event(1, WHEEL, 1)
    + event(1, LEFT, 1) + event(1, SYN) + event(1, DX, 50) + event(1, LEFT, 0)
    + event(1, SYN) + event(1, DROPPED),
    "pad": world() + PAD + b"".join(
        fingers(2, steps, count) + LATER
        for steps in (0, 9) for count in (1, 2, 3)) + event(2, LEFT, 1)
    + event(2, SYN) + event(2, DROPPED) + event(2, SYN),
    "pen": world() + PEN + event(3, TOOL, 1) + event(3, AX, 900)
    + event(3, AY, 900) + event(3, SYN) + event(3, TIP, 1) + event(3, SYN)
    + event(3, STYLUS, 1) + event(3, SYN) + event(3, TOOL, 0) + event(3, SYN),
    "keys": world() + KEYS + event(4, SHIFT, 1) + event(4, A, 1) + event(4, SYN)
    + event(4, CAPS, 1) + event(4, CAPS, 0) + event(4, SYN)})
