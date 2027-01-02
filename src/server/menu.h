/* Copyright (C) 2026 ravindu644 <droidcasts@protonmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef ZG_MENU_H
#define ZG_MENU_H

#include <stdbool.h>

/* Where the menu's parts are, for menu.c and for the tests that tap them. All
 * sizes are in u, the splash's unit. The design: docs/research/menu.md. */

/* The splash's design is 360 by 780. The short side against 360 and the long
 * one against 780, so a turned panel keeps the size of a key under a finger. */
static inline double menu_u(int width, int height) {
  const double s = width < height ? width : height,
               l = width < height ? height : width;
  return s / 360 < l / 780 ? s / 360 : l / 780;
}

#define MENU_EDGE 12 /* from the glass's edges: curved ones lose touches */

/* The handle on the glass's side: a bar, and a wider and taller place behind it
 * that a finger may land on. Distances are inward from that side. */
#define MENU_BAR_D 4
#define MENU_BAR_W 6
#define MENU_BAR_H 64
#define MENU_LAYER_W 16 /* its layer, which the bar grows in */
#define MENU_LAYER_H 80
#define MENU_ZONE_D 32
#define MENU_ZONE_H 88
#define MENU_CORNER 40   /* the zone keeps this far from the top and bottom */
#define MENU_SLOP 8      /* within this a finger has not moved */
#define MENU_SWIPE 16    /* this far inward, the menu opens */
#define MENU_HOLD_MS 500 /* this long still, the handle can be moved */

enum menu_tab {
  TAB_SCREEN,
  TAB_ROTATION,
  TAB_INPUT,
  TAB_ANDROID,
  TAB_MORE,
  MENU_TABS
};

/* In the order of their rows. What each one is: menu_page.c's table. */
enum menu_setting {
  SET_NONE,
  SET_MOVE, /* to the monitor, or back to the phone */
  SET_ZOOM,
  SET_BRIGHTNESS,
  SET_REFRESH,
  SET_CAMERA,
  SET_TURN,
  SET_AUTO,
  SET_DIRECTIONS,
  SET_KEYBOARD,
  SET_TOUCH,
  SET_SPEED,
  SET_LEAVE,
  SET_ABOUT,
  MENU_SETTINGS
};

enum menu_kind {
  ITEM_NONE,
  ITEM_ROW,   /* a setting's place, and the line above it */
  ITEM_BAR,   /* under the one setting that stays over the desktop */
  ITEM_NAV,   /* under the tabs */
  ITEM_TITLE, /* text */
  ITEM_TEXT,
  ITEM_NOTE,
  ITEM_VALUE,
  ITEM_NAME,
  ITEM_ABOUT,
  ITEM_LESS, /* the round keys beside the steps */
  ITEM_MORE,
  ITEM_STEP, /* value: which of the steps */
  ITEM_SWITCH,
  ITEM_PILL,   /* under the choices */
  ITEM_CHOICE, /* value: which */
  ITEM_DIRECTION,
  ITEM_BUTTON,
  ITEM_CLOSE,
  ITEM_TAB,
};

/* One thing on the glass: where it is, what it does and how it looks. Two are
 * the same when their bytes are. */
struct menu_item {
  int kind, setting, value;
  float x, y, w, h; /* in u, where a finger takes it too */
  bool lit, off, pressed;
  char text[72];
};
#define MENU_ITEMS 96

#define STEPS_MOST 16
#define MENU_BRIGHTNESS_LEAST 10 /* the menu never blacks the panel out */

/* All that the menu's look comes from. */
struct menu_view {
  int width, height; /* of the glass as the guest sees it, turned, in pixels */
  int camera;        /* lines of it that the camera is in */
  int turn;          /* which side those are on */
  double handle;     /* how far down the handle's middle is, in pixels */
  bool open;
  int tab, alone; /* alone: the setting that stays over the desktop, or none */
  bool plugged, on; /* a monitor is there, and the guest is on it */
  bool has_camera, takeover;
  const int *rates; /* the panel's, rising */
  int rate_count;
  int values[MENU_SETTINGS]; /* in the units of CONTROL_* */
  const char *note;          /* what just happened, or "" */
  struct {
    int kind, setting, value;
  } pressed;
};

/* What there is, bottom first. Returns how many. */
int menu_page(const struct menu_view *view, struct menu_item items[MENU_ITEMS]);
/* The topmost one that takes a finger at x, y in u, or NULL beside them all. */
const struct menu_item *menu_item_at(const struct menu_item *items, int count,
                                     double x, double y);
/* The one of that kind, for the tests. */
const struct menu_item *menu_find(const struct menu_item *items, int count,
                                  int kind, int setting, int value);
/* Whether the setting is there now. */
bool menu_has(const struct menu_view *view, int setting);
/* Whether a change of it is seen on the desktop: the rest steps aside. */
bool menu_steps_aside(int setting);
/* The values its keys go through, rising. */
int menu_steps(const struct menu_view *view, int setting,
               int steps[STEPS_MOST]);
/* The one a key goes to, or the one it has when there is no other. */
int menu_next(const struct menu_view *view, int setting, bool up);

/* The highest and the lowest the handle's middle goes. With Zygone's keyboard
 * up, keyboard pixels tall, its zone stays 8u clear of the keys. */
static inline void menu_handle_range(int width, int height, int keyboard,
                                     double *top, double *bottom) {
  const double u = menu_u(width, height);
  *top = (MENU_CORNER + MENU_ZONE_H / 2) * u;
  *bottom = keyboard > 0 ? height - keyboard - (MENU_ZONE_H / 2 + 8) * u
                         : height - *top;
}

/* The handle's middle where it was put: on the left or the right side, place
 * of 1000 of the way down what it can reach. */
static inline void menu_button_at(int width, int height, int keyboard,
                                  int right, int place, double *x, double *y) {
  const double middle = (MENU_BAR_D + MENU_BAR_W / 2) * menu_u(width, height);
  double top, bottom;
  menu_handle_range(width, height, keyboard, &top, &bottom);
  *x = right ? width - middle : middle;
  *y = top + (bottom - top) * place / 1000;
}

/* Whether a finger at x, y is on the handle whose middle is at bx, by. */
static inline int menu_on_handle(int width, int height, double bx, double by,
                                 double x, double y) {
  const double u = menu_u(width, height), zone = MENU_ZONE_D * u, dy = y - by;
  const int right = bx > width / 2.0;
  return (right ? x >= width - zone : x <= zone) &&
         dy >= -MENU_ZONE_H / 2 * u && dy <= MENU_ZONE_H / 2 * u;
}

/* Where it starts: on the right, at the height of a thumb. */
#define MENU_RIGHT 1
#define MENU_PLACE 720

#endif
