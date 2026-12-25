# Copyright (C) 2026 ravindu644 <droidcasts@protonmail.com>
# SPDX-License-Identifier: GPL-3.0-or-later
"""The VirGL server against clients that lie: it may drop one, and not crash or hang. usage: test_virgl.py SERVER"""
import os
import socket
import struct
import subprocess
import sys

CAPS, CREATE, GET, PUT, SUBMIT, RENDERER = 1, 2, 4, 5, 6, 8
VERSION, CREATE2, BLOB, SUBMIT2, EXPORT = 11, 12, 18, 24, 38
MOST = 0xffffffff


def words(*values):
    return struct.pack(f"<{len(values)}I", *values)


HELLO = words(5, RENDERER) + b"test\0"
# A render target, 64x64 in RGBA8
PICTURE = words(10, CREATE, 1, 2, 67, 2, 64, 64, 1, 1, 0, 0)

ATTACKS = {
    "nothing": b"",
    "half a header": b"\1\2\3",
    "a command before its hello": words(0, CAPS),
    "a name of 4 GB": words(MOST, RENDERER),
    "a name that is cut off": words(1000, RENDERER) + b"test",
    "command 0": HELLO + words(0, 0),
    "a command there is none of": HELLO + words(0, MOST),
    "commands of 16 GB": HELLO + words(MOST, SUBMIT),
    "commands that are cut off": HELLO + words(1000, SUBMIT) + words(1, 2, 3),
    "commands of rubbish": HELLO + words(256, SUBMIT) + bytes(range(256)) * 4,
    "batches without number": HELLO + words(1, VERSION, 4) + words(2, SUBMIT2, MOST, MOST),
    "a picture as large as it gets": HELLO + words(10, CREATE, 1, 2, 67, 2, MOST, MOST, MOST, MOST, MOST, MOST),
    "a shared picture as large as it gets": HELLO + words(1, VERSION, 2)
    + words(11, CREATE2, 1, 2, 67, 2, MOST, MOST, MOST, MOST, MOST, MOST, MOST),
    "a blob of 16 EB": HELLO + words(1, VERSION, 4) + words(6, BLOB, 1, 1, MOST, MOST, 1, 0),
    "pixels for no picture": HELLO + words(11, PUT, 9, 0, 0, 0, 0, 0, 0, 64, 64, 1, 16384) + bytes(16384),
    "pixels past the picture": HELLO + PICTURE + words(11, PUT, 1, 0, 256, 0, MOST, MOST, 0, 64, 64, 1, 16) + bytes(16),
    "to read past the picture": HELLO + PICTURE + words(11, GET, 1, 9, MOST, MOST, MOST, MOST, 0, MOST, MOST, 1, 16),
    "a file of no picture": HELLO + words(1, VERSION, 4) + words(1, EXPORT, 99),
}


def serve(sent):
    """What the server answers, and how it ended."""
    ours, theirs = socket.socketpair()
    server = subprocess.Popen([sys.argv[1], "gles"], preexec_fn=lambda: os.dup2(theirs.fileno(), 3), pass_fds=[3],
                              stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
    theirs.close()
    ours.settimeout(20)
    answer = b""
    try:
        ours.sendall(sent)
        ours.shutdown(socket.SHUT_WR)
        while chunk := ours.recv(65536):
            answer += chunk
    except (BrokenPipeError, ConnectionResetError):
        pass
    said = server.communicate(timeout=20)[1].decode(errors="replace")
    ours.close()
    return answer, server.returncode, said


failed = 0
for name, sent in {**ATTACKS, "a client that is right": HELLO + PICTURE + words(0, CAPS)}.items():
    answer, status, said = serve(sent)
    good = name in ATTACKS or len(answer) > 300
    print(f"{name}: {len(answer)} bytes, status {status}")
    if status != 0 or not good:
        print("FAILED\n" + said[-3000:])
        failed = 1
sys.exit(failed)
