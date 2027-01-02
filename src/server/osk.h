/* Copyright (C) 2026 ravindu644 <droidcasts@protonmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef ZG_OSK_H
#define ZG_OSK_H

#include <stdbool.h>

/* Where the on-screen keyboard's keys are, for osk.c and for the test that taps
 * them. Sizes are in u, menu_u()'s unit: x from the panel's left, y from the
 * keyboard's top. The design: docs/research/osk.md. */

#define OSK_EDGE 12
#define OSK_GAP 4
#define OSK_ROWS 5 /* the strip, then four */

/* The floating keyboard: a fixed width in u, a drag bar above it and the
 * candidate bar under the drag bar. */
#define OSK_FLOAT_W 340.0
#define OSK_DRAG_H 26.0
#define OSK_CAND_H 0.0
#define OSK_TOTAL_H (OSK_DRAG_H + 250.0)
#define OSK_Y0 OSK_DRAG_H

/* A row's slots, by where they go. */
enum osk_row {
  OSK_TEN,     /* ten keys: the strip, digits, F1 to F10 */
  OSK_STAGGER, /* nine, half a key in: a to l */
  OSK_SHIFT,   /* a wide key, seven, a wide key */
  OSK_BOTTOM,  /* a wide key, three, the space, two, a wide key */
  OSK_FN_TOP,  /* the ten columns, with Super across four of them */
  OSK_FN_NAV,  /* Shift, four navigation keys, Backspace */
};

struct osk_grid {
  double width, height; /* of the keyboard */
  double unit, step, half, wide, x1, space, nav;
  double top[OSK_ROWS], tall[OSK_ROWS];
};

/* For a panel width u across, on its side when landscape. */
static inline struct osk_grid osk_grid(double width, bool landscape) {
  static const double portrait_top[] = {8, 52, 100, 148, 196},
                      landscape_top[] = {6, 42, 78, 114, 150};
  struct osk_grid g = {.width = width, .height = landscape ? 194.0 : 250.0};
  for (int i = 0; i < OSK_ROWS; i++) {
    g.top[i] = landscape ? landscape_top[i] : portrait_top[i];
    g.tall[i] = landscape ? (i ? 32 : 30) : (i ? 42 : 36);
  }
  g.unit = (width - 2 * OSK_EDGE - 9 * OSK_GAP) / 10;
  g.step = g.unit + OSK_GAP;
  g.half = g.step / 2;
  g.wide = g.unit + g.half;
  g.x1 = OSK_EDGE + g.wide + OSK_GAP;
  g.space = 3 * g.unit + 2 * OSK_GAP;
  g.nav = (width - 2 * OSK_EDGE - 2 * g.wide - 12 - 3 * OSK_GAP) / 4;
  return g;
}

/* Slot i of a row of that kind: its left and its width. */
static inline void osk_slot(const struct osk_grid *g, enum osk_row row, int i,
                            double *x, double *width) {
  const double right = g->width - OSK_EDGE - g->wide;
  *x = OSK_EDGE;
  *width = g->unit;
  switch (row) {
  case OSK_TEN:
    *x = OSK_EDGE + i * g->step;
    break;
  case OSK_STAGGER:
    *x = OSK_EDGE + g->half + i * g->step;
    break;
  case OSK_SHIFT:
    *x = i == 0 ? OSK_EDGE : i == 8 ? right : g->x1 + (i - 1) * g->step;
    *width = i == 0 || i == 8 ? g->wide : g->unit;
    break;
  case OSK_BOTTOM: {
    static const int column[] = {0, 0, 1, 2, 5, 6};
    *x = i == 0 ? OSK_EDGE : i == 6 ? right : g->x1 + column[i] * g->step;
    *width = i == 0 || i == 6 ? g->wide : i == 3 ? g->space : g->unit;
    break;
  }
  case OSK_FN_TOP:
    *x = OSK_EDGE + (i < 3 ? i : i + 3) * g->step;
    *width = i == 2 ? 4 * g->step - OSK_GAP : g->unit;
    break;
  case OSK_FN_NAV:
    *x = i == 0   ? OSK_EDGE
         : i == 5 ? right
                  : OSK_EDGE + g->wide + 6 + (i - 1) * (g->nav + OSK_GAP);
    *width = i == 0 || i == 5 ? g->wide : g->nav;
    break;
  }
}

#endif
