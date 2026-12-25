/* Copyright (C) 2026 ravindu644 <droidcasts@protonmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef ZG_GUEST_FILES_H
#define ZG_GUEST_FILES_H

/* Where a guest finds Zygone's files: the folder below, bound into it here. */
#define GUEST_DIR "/run/zygone"
#define GUEST_SOCKET GUEST_DIR "/wayland-0"

/* Zygone's folder for them, on the phone. A container gets it with a bind mount
 * to GUEST_DIR, from its own settings or from `zygone takeover`. It is made
 * once and never removed, so a bind always finds it, and the files inside come
 * and go with Zygone. ZG_DIR "/guest". */
#define HOST_DIR "/data/local/zygone/guest"
#define HOST_SOCKET HOST_DIR "/wayland-0"
#define HOST_FRESH HOST_DIR "/.wayland-0" /* the socket, until it is ready */
#define HOST_VIRGL HOST_DIR "/virgl"      /* Mesa's VTEST_SOCKET_NAME */
#define HOST_SPEAKER HOST_DIR "/speaker"
#define HOST_CONTROL HOST_DIR "/control" /* settings, a line each */
#define HOST_ENV HOST_DIR "/env"

/* How much sound waits in the speaker's pipe: 43 ms of it. With the 64 KiB that
 * a pipe has by itself it would be 341. */
#define SPEAKER_PIPE_BYTES 8192

#endif
