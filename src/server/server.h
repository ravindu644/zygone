/* Copyright (C) 2026 ravindu644 <droidcasts@protonmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef ZG_SERVER_H
#define ZG_SERVER_H

#include "panel.h"

struct server;

/* One line for the log: logcat's tag zygone on a phone, stderr in the tests.
 * The program that runs the server provides it. Every time the server gives
 * up a faster way, it says why here, once each time the reason changes. */
void server_log(const char *format, ...) __attribute__((format(printf, 1, 2)));

struct server_events {
  /* A client has something to show. Call server_show() when the panel is ours.
   */
  void (*picture)(void *data);
  /* A client draws with the GPU. Answer with server_add_gpu() if its driver
   * puts no fences on buffers. May be NULL. */
  void (*gpu_user)(void *data, int pid);
  /* The guest is in use: a frame reached the panel, or a finger touched it.
   * Often, every frame. May be NULL. */
  void (*active)(void *data, bool touch);
  /* The guest asked for a setting through its control pipe, or the menu did.
   * kind is CONTROL_MOUSE, _TOUCHPAD, _TURN, _ZOOM, _BUTTON, _CUTOUT,
   * _REFRESH or _BRIGHTNESS, and value is in its range already. May be NULL. */
  void (*setting)(void *data, int kind, int value);
  /* "Back to Android" in the menu. May be NULL. */
  void (*leave)(void *data);
  /* The menu is about to open: answer with server_monitor() and
   * server_takeover(). Or, there false, it is gone. May be NULL. */
  void (*menu)(void *data, bool there);
  /* "Move" in the menu, to the monitor or back. May be NULL. */
  void (*move)(void *data);
  void *data;
  /* How long the panel stays ours with no window. Desktops restart parts of
   * themselves. */
  int empty_ms;
};

/* Serves the listening socket until the last picture is gone, then returns.
 * listen_fd -1: there is no socket, and clients come by server_add_client(). */
struct server *server_create(int listen_fd, struct panel *panel,
                             const struct server_events *events);
/* A connected client, which whoever accepted it let in. Takes the fd, and
 * closes it if it cannot be served. */
bool server_add_client(struct server *server, int fd);
void server_watch(struct server *server, int fd,
                  void (*readable)(int fd, void *data), void *data);
/* Reads lines such as "rotate 90" from fd, the guest's control pipe, and hands
 * each one that is a setting to events.setting. fd stays open while it runs.
 */
void server_settings(struct server *server, int fd);
/* Another events.empty_ms, from the next time that the last window goes. */
void server_empty_ms(struct server *server, int ms);
void server_show(struct server *server);
/* Android's UI shows again while the guest stays connected: no frame is asked
 * for, and no touchscreen, keyboard or mouse is read. server_show() and a new
 * touchscreen bring it back. */
void server_hide(struct server *server);
/* A tap of the phone's Volume Up or Down for the window with the keyboard: its
 * desktop sets its own volume, and shows it. */
void server_volume(struct server *server, bool up);
/* A tap of the lock key some keyboards have, for the same window: the phone
 * goes to sleep, and a desktop that has something on that key locks itself. Not
 * the power key: Plasma asks whether to shut down, behind a dark panel. And not
 * for a desktop that runs as root: Ubuntu 26.04's Plasma refuses root even with
 * the right password (its /usr/lib/pam.d/kde), and nobody could unlock it. */
void server_lock_key(struct server *server);
/* The panel's brightness in percent, 1 to 100, as the menu shows it. */
void server_brightness(struct server *server, int percent);
/* Whether a monitor is plugged in, and whether the guest is shown on it. The
 * menu offers the way to the other screen, and on a monitor nothing that is the
 * phone's. */
void server_monitor(struct server *server, bool plugged, bool on);
/* Whether Android's UI is gone: the menu says what the way back does. */
void server_takeover(struct server *server, bool on);
/* The way back from a setting was found once: no note says it any more. */
void server_hinted(struct server *server, bool hinted);
/* The orientations that the menu's arrows leave out, as in CONTROL_TURNS. */
void server_turns(struct server *server, int barred);
/* Whether auto-rotate is on, for the menu's switch. */
void server_auto(struct server *server, bool on);
/* The rates the panel can be held at, in Hz, at most RATES_MOST. The menu has
 * them from two on. */
#define RATES_MOST 16
void server_rates(struct server *server, const int *rates, int count);
/* The panel's size or turn changed: windows and outputs are told. */
void server_resized(struct server *server);
/* fd gives struct input_event from a multi-touch screen whose axes end at max_x
 * and max_y. pressure: it has ABS_MT_PRESSURE. */
bool server_add_touch(struct server *server, int fd, int max_x, int max_y,
                      bool pressure);
/* The same from a keyboard, a mouse, or one that is both. Takes the fd. */
bool server_add_device(struct server *server, int fd, bool keyboard,
                       bool mouse);
/* The same from a real touchpad, which moves the mouse in either mode of the
 * touchscreen. Takes the fd. */
struct touchpad; /* control.h's */
bool server_add_pad(struct server *server, int fd,
                    const struct touchpad *shape);
/* The same from a pen on the screen, which moves the mouse to where it is.
 * Takes the fd. */
struct pen; /* control.h's */
bool server_add_pen(struct server *server, int fd, const struct pen *shape);
/* The client's own descriptor of /dev/kgsl-3d0. Takes the fd. */
void server_add_gpu(struct server *server, int pid, int fd);
/* In percent: 100 is a pixel for each step of the mouse. No desktop can set it,
 * they only get told where the pointer is. */
void server_mouse_speed(struct server *server, int percent);
/* Whether the touchscreen moves the mouse, as a laptop's touchpad does. */
void server_touchpad(struct server *server, bool on);
/* Where the menu's button goes: CONTROL_BUTTON's number. */
void server_menu_place(struct server *server, int place);
/* Draws nothing and hears nothing, until server_show(). */
void server_sleep(struct server *server);
void server_run(struct server *server);
void server_stop(struct server *server);
void server_destroy(struct server *server);

#endif
