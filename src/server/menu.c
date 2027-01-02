/* Copyright (C) 2026 ravindu644 <droidcasts@protonmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later */
/* Zygone's own settings: a handle on the glass's side that a finger taps or
 * swipes in from, and a page over all of the glass with a tab for each kind.
 * They are drawn above the guest and touched before it, so they still work when
 * a desktop has turned or scaled itself and broken its own touch. What changes
 * the picture stays alone over it, and the rest steps aside.
 *
 * menu_page.c says what there is and where. A tap's new value is drawn at once
 * and asked for after that, as a line in the control pipe would; the change
 * comes back through server_resized() and the others, which draw the menu
 * again. Only the rows that are not as they were are drawn and copied: a whole
 * page took 57 ms on the A16 and 105 on the A01. */
#include "menu.h"

#include "../include/control.h"
#include "../include/zygone.h"
#include "draw.h"
#include "internal.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SPARE_MS 50 /* the last picture is back from the panel by then */
#define AHEAD_MS 10
#define IDLE_MS 4000 /* untouched this long, the handle fades */
#define IDLE_FADE 0.45
#define NOTE_MS 2600
#define ANSWER_MS 1000 /* zygone's answer to a setting takes a few */

/* The splash's greys. */
#define INK 0xf2f2f2u
#define KEY 0x262626u
#define HELD_KEY                                                               \
  0x3a3a3au /* under a finger, and a step that is not reached                  \
             */
#define LABEL 0xa8a8a8u
#define BAR 0x111111u

/* What a finger on the handle is doing. */
enum phase {
  PRESSED, /* down, and not yet anything else */
  ARMED,   /* held still: the handle can be moved */
  MOVING,
  DONE, /* opened, or let go of: the rest of the touch does nothing */
};

enum glyph {
  PLUS,
  MINUS,
  TURN_LEFT,
  TURN_RIGHT,
  ROTATE,
  ANDROID,
  KEYBOARD, /* a keyboard's outline, its keys and space */
  MONITOR,  /* one on its foot */
  PHONE,
  SLIDERS,
  CROSS,
  TICK,
  HELD, /* + 0 to 3: a phone turned so many quarters */
};

/* A glyph drawn on a 24 by 24 grid, the box's top left at x, y. ground is the
 * colour under it, for holes. */
static void glyph(const struct canvas *c, int which, double x, double y,
                  double box, uint32_t ink, uint32_t ground) {
  const double s = box / 24;
#define LINE(x0, y0, x1, y1, w)                                                \
  draw_segment(c, x + (x0) * s, y + (y0) * s, x + (x1) * s, y + (y1) * s,      \
               (w) * s, ink)
#define ARC(cx, cy, r, start, sweep, w)                                        \
  draw_arc(c, x + (cx) * s, y + (cy) * s, (r) * s, (start) * DEG,              \
           (sweep) * DEG, (w) * s, ink)
/* A rounded rectangle's line, centred on x0..x1, y0..y1. */
#define OUTLINE(x0, y0, x1, y1, r, w)                                          \
  draw_round_frame(c, x + ((x0) - (w) / 2) * s, y + ((y0) - (w) / 2) * s,      \
                   ((x1) - (x0) + (w)) * s, ((y1) - (y0) + (w)) * s,           \
                   ((r) + (w) / 2) * s, (w) * s, ink)
#define DEG (M_PI / 180)
  switch (which) {
  case PLUS:
    LINE(12, 5, 12, 19, 1.75);
    /* fall through */
  case MINUS:
    LINE(5, 12, 19, 12, 1.75);
    break;
  case TURN_RIGHT: /* most of a circle, and its head */
    ARC(12, 12, 7, -45, 315, 1.75);
    LINE(14, 5, 10.5, 1.5, 1.75);
    LINE(14, 5, 10.5, 8.5, 1.75);
    break;
  case TURN_LEFT: /* the same, mirrored */
    ARC(12, 12, 7, -90, 315, 1.75);
    LINE(10, 5, 13.5, 1.5, 1.75);
    LINE(10, 5, 13.5, 8.5, 1.75);
    break;
  case ROTATE: /* a phone, and an arrow round it */
    ARC(12, 12, 8, -30, 300, 1.75);
    LINE(14, 4, 11, 1, 1.75);
    LINE(14, 4, 11, 7, 1.75);
    OUTLINE(9, 7.5, 15, 16.5, 1.5, 1.5);
    break;
  case ANDROID:
    /* The Android robot is reproduced or modified from work created and shared
     * by Google and used according to terms described in the Creative Commons
     * 3.0 Attribution License. Its head: a half disc, two eyes cut out of it,
     * two antennae. */
    draw_half_disc(c, x + 12 * s, y + 17.5 * s, 9 * s, ink);
    draw_circle(c, x + 8.6 * s, y + 14.1 * s, 1.15 * s, ground);
    draw_circle(c, x + 15.4 * s, y + 14.1 * s, 1.15 * s, ground);
    LINE(7.4, 10.7, 5.1, 7.4, 1.5);
    LINE(16.6, 10.7, 18.9, 7.4, 1.5);
    break;
  case KEYBOARD:
    OUTLINE(2, 6, 22, 18, 2.5, 1.75);
    for (int i = 0; i < 4; i++)
      draw_circle(c, x + (6 + 4 * i) * s, y + 10 * s, s, ink);
    LINE(8, 14, 16, 14, 2);
    break;
  case MONITOR:
    OUTLINE(2, 4, 22, 17, 2.5, 1.75);
    LINE(12, 17, 12, 21, 1.75);
    LINE(8, 21, 16, 21, 1.75);
    break;
  case PHONE:
    OUTLINE(6, 2, 18, 22, 3, 1.75);
    LINE(10.5, 18.5, 13.5, 18.5, 1.75);
    break;
  case SLIDERS:
    LINE(4, 7, 13, 7, 1.75);
    LINE(19, 7, 20, 7, 1.75);
    LINE(4, 17, 5, 17, 1.75);
    LINE(11, 17, 20, 17, 1.75);
    draw_ring(c, x + 16 * s, y + 7 * s, 2.5 * s, 1.75 * s, ink);
    draw_ring(c, x + 8 * s, y + 17 * s, 2.5 * s, 1.75 * s, ink);
    break;
  case CROSS:
    LINE(6, 6, 18, 18, 1.75);
    LINE(18, 6, 6, 18, 1.75);
    break;
  case TICK:
    LINE(6, 12.5, 10.5, 17, 1.75);
    LINE(10.5, 17, 18.5, 8, 1.75);
    break;
  case HELD: /* as it is held: its camera says where its top is */
    OUTLINE(6.5, 2, 17.5, 22, 2.5, 1.75);
    draw_round_rect(c, x + 10 * s, y + 4 * s, 4 * s, 2.6 * s, 1.2 * s, ink);
    break;
  case HELD + 1:
    OUTLINE(2, 6.5, 22, 17.5, 2.5, 1.75);
    draw_round_rect(c, x + 4 * s, y + 10 * s, 2.6 * s, 4 * s, 1.2 * s, ink);
    break;
  case HELD + 2:
    OUTLINE(6.5, 2, 17.5, 22, 2.5, 1.75);
    draw_round_rect(c, x + 10 * s, y + 17.4 * s, 4 * s, 2.6 * s, 1.2 * s, ink);
    break;
  case HELD + 3:
    OUTLINE(2, 6.5, 22, 17.5, 2.5, 1.75);
    draw_round_rect(c, x + 17.4 * s, y + 10 * s, 2.6 * s, 4 * s, 1.2 * s, ink);
    break;
  }
#undef LINE
#undef ARC
#undef OUTLINE
#undef DEG
}

static double u_of(const struct panel *panel) {
  return menu_u(panel->width, panel->height);
}

/* The glass's pixels to the panel's one: all of this is drawn at that. */
static double density(const struct panel *panel) {
  return (panel->zoom > 0 ? panel->zoom : 100) / 100.0;
}

static void glass_size(const struct panel *panel, int *width, int *height) {
  const bool side = panel->turn % 180 != 0;
  *width = side ? panel->glass.height : panel->glass.width;
  *height = side ? panel->glass.width : panel->glass.height;
}

/* A line of text, at a quarter of a pixel: a hair's difference, as between a
 * page drawn whole and a few rows of it, gave its edges another grey. */
static void words(const struct canvas *c, double cx, double cy, double size,
                  double room, uint32_t colour, const char *line) {
  draw_text(c, round(cx * 4) / 4, round(cy * 4) / 4, size, room, colour, line);
}
/* The same, its left end at x and its middle at y. */
static void text_from(const struct canvas *c, double x, double y, double size,
                      double room, uint32_t colour, const char *line) {
  const double wide = fmin(draw_text_width(size, line), room);
  words(c, x + wide / 2, y, size, room, colour, line);
}

/* On the glass's pixels, so that straight edges are sharp. */
static void plate(const struct canvas *c, double left, double top, double w,
                  double h, double r, uint32_t colour) {
  const double x = round(left), y = round(top);
  draw_round_rect(c, x, y, round(left + w) - x, round(top + h) - y, r, colour);
}
static void edge(const struct canvas *c, double left, double top, double w,
                 double h, double r, double u) {
  const double x = round(left), y = round(top);
  draw_round_frame(c, x, y, round(left + w) - x, round(top + h) - y, r,
                   fmax(round(u), 1), draw_colour(INK, 0.12));
}

/* A glyph over a line of text, both in the middle of a place h tall. */
static void over(const struct canvas *c, double u, int which, double gap,
                 double x, double y, double w, double h, uint32_t ink,
                 uint32_t ground, const char *line) {
  const double top = y + (h - (24 + gap + 13.2) * u) / 2;
  glyph(c, which, x + w / 2 - 12 * u, top, 24 * u, ink, ground);
  words(c, x + w / 2, top + (24 + gap + 6.6) * u, 12 * u, w, ink, line);
}

/* One thing of the page on c, whose first row is the page's top. */
static void draw_item(const struct canvas *c, double u, int top,
                      const struct menu_item *item) {
  const double x = round(item->x * u), y = round(item->y * u) - top,
               w = item->w * u, h = item->h * u, middle = y + h / 2,
               a = item->off ? 0.35 : 1;
  const uint32_t ink = draw_colour(INK, a), label = draw_colour(LABEL, 1),
                 black = draw_colour(0, 1),
                 key = draw_colour(item->pressed ? HELD_KEY : KEY, a);
  const char *const text = item->text;
  switch (item->kind) {
  case ITEM_ROW:
    plate(c, x, y, w, fmax(u, 1), 0, draw_colour(INK, 0.12));
    break;
  case ITEM_BAR:
  case ITEM_NAV:
  case ITEM_NOTE:
    plate(c, x, y, w, h, 22 * u, draw_colour(BAR, 1));
    edge(c, x, y, w, h, 22 * u, u);
    words(c, x + w / 2, middle, 14 * u, w, ink, text);
    break;
  case ITEM_TITLE:
    text_from(c, x, middle, 30 * u, w, ink, text);
    break;
  case ITEM_TEXT:
    text_from(c, x, middle, 13 * u, w, label, text);
    break;
  case ITEM_NAME:
    text_from(c, x, middle, 15 * u, w, ink, text);
    break;
  case ITEM_VALUE: {
    const bool word = item->setting == SET_MOVE;
    const double size = (word ? 16 : item->value) * u;
    words(c, x + w - fmin(draw_text_width(size, text), w) / 2, middle, size, w,
          word ? label : ink, text);
    break;
  }
  case ITEM_ABOUT:
    draw_penguin(c, x, y + 4 * u, 68 * u, ink);
    draw_name(c, x + 71 * u, y + 18 * u, 24 * u, ink);
    text_from(c, x + 71 * u, y + 43 * u, 13 * u, w - 71 * u, label,
              "v" ZG_VERSION " (" ZG_GIT_REV ")");
    text_from(c, x + 71 * u, y + 63 * u, 13 * u, w - 71 * u, label,
              "github.com/ravindu644/zygone");
    break;
  case ITEM_LESS:
  case ITEM_MORE: {
    const bool more = item->kind == ITEM_MORE;
    draw_circle(c, x + w / 2, middle, 22 * u, key);
    glyph(c,
          item->setting == SET_TURN ? more ? TURN_RIGHT : TURN_LEFT
          : more                    ? PLUS
                                    : MINUS,
          x + 12 * u, y + 12 * u, 20 * u, ink, key);
    break;
  }
  case ITEM_STEP:
    plate(c, x + 2 * u, y + 18 * u, w - 4 * u, 8 * u, 3 * u,
          item->lit ? ink : draw_colour(HELD_KEY, a));
    break;
  case ITEM_SWITCH: {
    const double tx = x + w - 44 * u, ty = middle - 13 * u;
    text_from(c, x, middle, 15 * u, w - 52 * u, ink, text);
    plate(c, tx, ty, 44 * u, 26 * u, 13 * u, item->lit ? ink : key);
    draw_circle(c, tx + (item->lit ? 31 : 13) * u, middle, 10 * u,
                item->lit ? black : label);
    break;
  }
  case ITEM_PILL:
    plate(c, x, y, w, h, 22 * u, key);
    break;
  case ITEM_CHOICE:
    if (item->lit || item->pressed)
      plate(c, x + 3 * u, y + 3 * u, w - 6 * u, h - 6 * u, 19 * u,
            item->lit ? ink : key);
    words(c, x + w / 2, middle, 13 * u, w - 16 * u, item->lit ? black : label,
          text);
    break;
  case ITEM_DIRECTION: {
    const double tx = x + w / 2, ty = y + 61 * u;
    plate(c, x, y, w, h, 14 * u, key);
    over(c, u, HELD + item->value, 2, x, y + 4 * u, w, 44 * u,
         item->lit ? ink : label, key, text);
    if (item->lit) {
      draw_circle(c, tx, ty, 9 * u, ink);
      glyph(c, TICK, tx - 7 * u, ty - 7 * u, 14 * u, black, ink);
    } else {
      draw_ring(c, tx, ty, 8.25 * u, 1.5 * u, draw_colour(0x6a6a6au, 1));
    }
    break;
  }
  case ITEM_BUTTON: {
    const double wide = draw_text_width(15 * u, text),
                 left = x + (w - wide - 30 * u) / 2;
    plate(c, x, y, w, h, 22 * u, key);
    glyph(c,
          item->setting == SET_LEAVE ? ANDROID
          : item->value              ? PHONE
                                     : MONITOR,
          left, middle - 10 * u, 20 * u, ink, key);
    text_from(c, left + 30 * u, middle, 15 * u, w, ink, text);
    break;
  }
  case ITEM_CLOSE:
    plate(c, x, y, w, h, 14 * u, key);
    edge(c, x, y, w, h, 14 * u, u);
    glyph(c, CROSS, x + 12 * u, y + 12 * u, 20 * u, ink, key);
    break;
  case ITEM_TAB: {
    static const enum glyph marks[MENU_TABS] = {PHONE, ROTATE, KEYBOARD,
                                                ANDROID, SLIDERS};
    if (item->lit)
      plate(c, x, y, w, h, 18 * u, ink);
    over(c, u, marks[item->value], 4, x, y, w, h, item->lit ? black : ink,
         item->lit ? ink : draw_colour(BAR, 1), text);
    break;
  }
  }
}

/* The handle's middle, where it was put. */
static void handle_middle(const struct server *server, double *x, double *y) {
  const struct panel *panel = server->panel;
  menu_button_at(panel->width, panel->height, osk_height(server),
                 !server->menu.left,
                 server->menu.placed ? server->menu.place : MENU_PLACE, x, y);
}

/* The handle's layer. Moving it only moves the layer: pixels NULL. While a
 * finger moves it, it is centred on x, y; else it lies on its side. */
static void put_handle(struct server *server, const uint32_t *pixels, int wide,
                       int tall, bool moving, double x, double y) {
  struct panel *panel = server->panel;
  const double k = density(panel);
  const double left = moving              ? x - wide / k / 2
                      : server->menu.left ? 0
                                          : panel->width - wide / k;
  panel->button(panel, pixels, wide, tall, (int)lround(left),
                (int)lround(y - tall / k / 2), k);
}

/* A bar with round ends, wide by tall, its outer side at d from the side of the
 * glass, which the layer lies on. */
static void bar(const struct canvas *c, bool left, double u, double d,
                double wide, double tall, uint32_t colour) {
  draw_round_rect(c, left ? d * u : c->width - (d + wide) * u,
                  (MENU_LAYER_H - tall) / 2 * u, wide * u, tall * u,
                  wide / 2 * u, colour);
}

static void draw_handle(struct server *server) {
  struct panel *panel = server->panel;
  struct menu_state *menu = &server->menu;
  if (!server->shown || menu->open) { /* the page has it all */
    if (menu->look[0])
      panel->button(panel, NULL, 0, 0, 0, 0, 1);
    memset(menu->look, 0, sizeof(menu->look));
    return;
  }
  const double u = u_of(panel) * density(panel); /* in the glass's pixels */
  const bool on = menu->handle;
  const int phase = on ? menu->phase : DONE, w = (int)ceil(MENU_LAYER_W * u),
            h = (int)ceil(MENU_LAYER_H * u),
            look[] = {w, h, phase == MOVING ? ARMED : phase, menu->left,
                      menu->idle};
  double x, y;
  handle_middle(server, &x, &y);
  if (phase == MOVING) {
    x = menu->last_x + menu->grab_x;
    y = menu->last_y + menu->grab_y;
  }
  if (!memcmp(look, menu->look, sizeof(look))) { /* only moved, if that */
    put_handle(server, NULL, w, h, phase == MOVING, x, y);
    return;
  }
  const struct canvas c = {calloc((size_t)w * (size_t)h, 4), w, h};
  if (!c.pixels)
    return;
  const double fade = menu->idle ? IDLE_FADE : 1;
  if (phase == ARMED || phase == MOVING) { /* the grip */
    const double gy = (MENU_LAYER_H - 72) / 2.0;
    draw_round_rect(&c, 0, gy * u, 16 * u, 72 * u, 8 * u,
                    draw_colour(KEY, 0.92));
    draw_round_frame(&c, 0, gy * u, 16 * u, 72 * u, 8 * u, u,
                     draw_colour(INK, 0.40));
    for (int i = -1; i <= 1; i++)
      draw_segment(&c, 5 * u, (MENU_LAYER_H / 2 + 6 * i) * u, 11 * u,
                   (MENU_LAYER_H / 2 + 6 * i) * u, 1.5 * u,
                   draw_colour(INK, 1));
  } else if (phase == PRESSED) { /* grown past the finger */
    bar(&c, menu->left, u, 3, 10, 80, draw_colour(KEY, 0.92));
    bar(&c, menu->left, u, 6.5, 3, 68, draw_colour(INK, 1));
  } else {
    bar(&c, menu->left, u, MENU_BAR_D, MENU_BAR_W, MENU_BAR_H,
        draw_colour(BAR, 0.55 * fade));
    bar(&c, menu->left, u, 6, 2, 52, draw_colour(INK, 0.85 * fade));
  }
  put_handle(server, c.pixels, w, h, phase == MOVING, x, y);
  memcpy(menu->look, look, sizeof(look));
  free(c.pixels);
}

static bool has_camera(const struct panel *panel) { return panel->camera > 0; }
static bool under_camera(const struct panel *panel) {
  return has_camera(panel) && panel->top == 0;
}

/* What a setting is now. */
static int value_of(const struct server *server, int setting) {
  const struct panel *panel = server->panel;
  const struct menu_state *menu = &server->menu;
  switch (setting) {
  case SET_ZOOM:
    return panel->zoom;
  case SET_BRIGHTNESS:
    return menu->brightness;
  case SET_REFRESH:
    return panel->hz;
  case SET_CAMERA:
    return under_camera(panel);
  case SET_TURN:
    return panel->turn;
  case SET_AUTO:
    return menu->follow;
  case SET_DIRECTIONS:
    return menu->barred;
  case SET_KEYBOARD:
    return server->osk.shown;
  case SET_TOUCH:
    return server->pad.on;
  case SET_SPEED:
    return (int)lround(server->pointer.speed * 100);
  }
  return 0;
}

static void view_of(struct server *server, struct menu_view *v) {
  const struct panel *panel = server->panel;
  struct menu_state *menu = &server->menu;
  *v = (struct menu_view){.camera = under_camera(panel) ? panel->camera : 0,
                          .turn = panel->turn,
                          .open = menu->open || (menu->ready && !menu->note),
                          .tab = menu->tab,
                          .plugged = menu->plugged,
                          .on = menu->on,
                          .has_camera = has_camera(panel),
                          .takeover = menu->takeover,
                          .rates = menu->rates,
                          .rate_count = menu->rate_count,
                          .note = menu->note ? menu->note : ""};
  glass_size(panel, &v->width, &v->height);
  double x;
  menu_button_at(v->width, v->height,
                 (int)lround(osk_height(server) * density(panel)), !menu->left,
                 menu->placed ? menu->place : MENU_PLACE, &x, &v->handle);
  for (int s = 0; s < MENU_SETTINGS; s++) {
    v->values[s] = value_of(server, s);
    /* Until ANSWER_MS, also when it is the same already: after a tap on + and
     * one on -, the answer to the first is still on its way. */
    if (menu->waits >> s & 1)
      v->values[s] = menu->asked[s];
  }
  if (!menu_has(v, menu->alone)) /* the monitor came, or went */
    menu->alone = SET_NONE;
  v->alone = menu->alone;
  if (!menu->handle && menu->down.kind) {
    v->pressed.kind = menu->down.kind;
    v->pressed.setting = menu->down.setting;
    v->pressed.value = menu->down.value;
  }
}

/* The rows from y1 to y2 of the page. */
static void draw_rows(const struct canvas *page, double u, bool opaque, int y1,
                      int y2, const struct menu_item *items, int count) {
  const struct canvas c = {page->pixels + (size_t)y1 * (size_t)page->width,
                           page->width, y2 - y1};
  const uint32_t ground = draw_colour(0, opaque ? 1 : 0);
  for (size_t i = 0; i < (size_t)c.width * (size_t)c.height; i++)
    c.pixels[i] = ground;
  for (int i = 0; i < count; i++)
    if (items[i].y * u < y2 && (items[i].y + items[i].h) * u > y1)
      draw_item(&c, u, y1, &items[i]);
}

struct rows {
  int y1, y2;
};
static int higher(const void *a, const void *b) {
  return ((const struct rows *)a)->y1 - ((const struct rows *)b)->y1;
}

/* Those of one list that are not in the other. */
static int differ(const struct menu_item *these, int count,
                  const struct menu_item *those, int others, double u,
                  int height, struct rows *rows) {
  int found = 0;
  for (int i = 0; i < count; i++) {
    int k = 0;
    while (k < others && memcmp(&these[i], &those[k], sizeof(*those)) != 0)
      k++;
    const int y1 = (int)floor(these[i].y * u) - 1,
              y2 = (int)ceil((these[i].y + these[i].h) * u) + 1;
    if (k == others)
      rows[found++] = (struct rows){y1 < 0 ? 0 : y1, y2 > height ? height : y2};
  }
  return found;
}

static void timer(struct server *server, struct wl_event_source **source,
                  wl_event_loop_timer_func_t when, int ms) {
  if (!*source)
    *source = wl_event_loop_add_timer(server->loop, when, server);
  if (*source)
    wl_event_source_timer_update(*source, ms);
}

static void forget_page(struct menu_state *menu) {
  free(menu->drawn);
  menu->drawn = NULL;
  menu->width = menu->height = menu->count = 0;
}
static void drop_page(struct server *server) {
  struct menu_state *menu = &server->menu;
  if (menu->given) {
    server->panel->menu(server->panel, NULL);
    if (server->events.menu)
      server->events.menu(server->events.data, false);
  }
  menu->given = false;
  forget_page(menu);
}
/* No page, and so no touch for it: it would take all of them unseen. */
static void no_page(struct server *server) {
  server->menu.open = server->menu.ready = false;
  server->menu.note = NULL;
  drop_page(server);
}

/* The page on what the panel gives for it, or only all that is missing there.
 */
static bool paint(struct server *server, bool ahead) {
  struct menu_state *menu = &server->menu;
  struct panel *panel = server->panel;
  struct canvas c;
  uint32_t has;
  if (!panel->menu_canvas(panel, menu->width, menu->height, ahead, &c, &has))
    return false;
  const double u = menu_u(menu->width, menu->height);
  for (int y = 0; y < menu->height; y++) {
    const int from = y;
    while (y < menu->height && menu->drawn[y] > has)
      y++;
    if (y > from)
      draw_rows(&c, u, menu->opaque, from, y, menu->items, menu->count);
  }
  return true;
}
static void give_page(struct server *server, uint32_t number, bool ahead) {
  const struct menu_state *menu = &server->menu;
  server->panel->menu(server->panel,
                      &(struct sheet){menu->width, menu->height, number,
                                      menu->opaque, menu->hidden, ahead});
}
static int spare(void *data);
/* The letters of a tab that was not open yet, one tab each time: they are kept,
 * and the first tap on it does not wait for them. Onto one row, so that nothing
 * else of it is drawn. */
static void draw_ahead(struct server *server) {
  struct menu_state *menu = &server->menu;
  struct menu_view view;
  struct menu_item items[MENU_ITEMS];
  view_of(server, &view);
  view.alone = SET_NONE;
  view.tab = menu->drawn_before++;
  const struct canvas row = {calloc((size_t)view.width, 4), view.width, 1};
  const int count = menu_page(&view, items);
  for (int i = 0; row.pixels && i < count; i++)
    draw_item(&row, menu_u(view.width, view.height), 0, &items[i]);
  free(row.pixels);
  timer(server, &menu->spare_timer, spare, AHEAD_MS);
}
/* A moment after each picture, when no finger waits for it: the one that the
 * next goes on gets what this one has, and that has less to draw then. */
static int spare(void *data) {
  struct server *server = data;
  if (server->menu.touched) { /* its lift would have to wait for this */
    timer(server, &server->menu.spare_timer, spare, SPARE_MS);
    return 0;
  }
  if (server->menu.given && paint(server, true))
    give_page(server, server->menu.number, true);
  if (server->menu.given && server->menu.drawn_before < MENU_TABS)
    draw_ahead(server);
  return 0;
}

static void draw_page(struct server *server) {
  struct panel *panel = server->panel;
  struct menu_state *menu = &server->menu;
  if (!server->shown || (!menu->open && !menu->ready && !menu->note)) {
    drop_page(server);
    return;
  }
  struct menu_view view;
  struct menu_item items[MENU_ITEMS];
  view_of(server, &view);
  const int count = menu_page(&view, items), height = view.height;
  const double u = menu_u(view.width, height);
  const bool opaque = view.open && !view.alone,
             hidden = !menu->open && !menu->note;
  struct rows rows[2 * MENU_ITEMS];
  int found;
  if (!menu->drawn || menu->width != view.width || menu->height != height ||
      opaque != menu->opaque) {
    menu->count = 0;
    uint32_t *drawn = realloc(menu->drawn, (size_t)height * 4);
    if (drawn)
      menu->drawn = drawn;
    if (menu->width != view.width) /* the letters have another size */
      menu->drawn_before = 0;
    if (!drawn) {
      server_log("no memory for the menu, %dx%d", view.width, height);
      no_page(server);
      return;
    }
    menu->width = view.width;
    menu->height = height;
    rows[0] = (struct rows){0, height};
    found = 1;
  } else {
    found = differ(items, count, menu->items, menu->count, u, height, rows);
    found +=
        differ(menu->items, menu->count, items, count, u, height, rows + found);
    qsort(rows, (size_t)found, sizeof(*rows), higher);
  }
  const uint32_t before = menu->number;
  for (int i = 0; i < found;) {
    struct rows all = rows[i++];
    while (i < found && rows[i].y1 <= all.y2) {
      all.y2 = rows[i].y2 > all.y2 ? rows[i].y2 : all.y2;
      i++;
    }
    if (all.y1 >= all.y2)
      continue;
    menu->number = before + 1;
    for (int y = all.y1; y < all.y2; y++)
      menu->drawn[y] = menu->number;
  }
  memcpy(menu->items, items, (size_t)count * sizeof(*items));
  menu->count = count;
  if (menu->given && menu->number == before && hidden == menu->hidden &&
      panel->turn == menu->turn && panel->top == menu->top)
    return;
  menu->hidden = hidden;
  menu->opaque = opaque;
  menu->turn = panel->turn;
  menu->top = panel->top;
  /* First: zygone raises the clock that this is drawn at. */
  const bool was = menu->given;
  menu->given = true; /* the answer may come at once, and draw */
  if (!was && server->events.menu)
    server->events.menu(server->events.data, true);
  const bool other = menu->number != before;
  if (other && !paint(server, false)) { /* the panel said why */
    no_page(server);
    return;
  }
  give_page(server, other ? menu->number : 0, false);
  timer(server, &menu->spare_timer, spare, SPARE_MS);
}

static int idle(void *data) {
  struct server *server = data;
  server->menu.idle = true;
  draw_handle(server);
  return 0;
}

/* Touched: the handle is seen whole, and fades again later. */
static void awake(struct server *server) {
  const bool was = server->menu.idle;
  server->menu.idle = false;
  timer(server, &server->menu.idle_timer, idle, IDLE_MS);
  if (was)
    draw_handle(server);
}

void menu_draw(struct server *server) {
  const struct panel *panel = server->panel;
  if (!panel->menu || !panel->button)
    return;
  if (server->shown && !server->menu.idle_timer)
    awake(server);
  draw_page(server);
  draw_handle(server);
  if (server->shown)
    pointer_covered(server); /* a finger may close what the mouse is on */
}

/* A setting changed: nothing of it is seen while the menu is not there. */
static void changed(struct server *server) {
  if (server->menu.open || server->menu.ready)
    menu_draw(server);
}

static int quiet(void *data) {
  struct server *server = data;
  server->menu.note = NULL;
  menu_draw(server);
  return 0;
}
static void say(struct server *server, const char *note) {
  server->menu.note = note;
  timer(server, &server->menu.note_timer, quiet, NOTE_MS);
}

/* An arrow, its tip where the mouse is. */
void menu_pointer(struct server *server, bool on) {
  struct panel *panel = server->panel;
  const double u = u_of(panel), k = density(panel), g = u * k;
  const int w = (int)ceil(14 * g), h = (int)ceil(18 * g);
  struct canvas c = {0};
  if (!panel->pointer || (!on && !server->menu.pointer))
    return;
  if (on && server->menu.pointer != w &&
      (c.pixels = calloc((size_t)w, h * 4))) {
    c.width = w;
    c.height = h;
    static const double x[] = {1, 1, 5, 11.5, 1}, y[] = {1, 16, 12, 11.5, 1};
    for (int row = 0; row < h; row++)
      for (int i = 0; i < w; i++) {
        const double ax = (i + 0.5) / g - 1, ay = (row + 0.5) / g - 1;
        if (ax > 0 && ay > ax && ay < (ax < 4 ? 15 - ax : 11.3 - ax / 13))
          c.pixels[row * w + i] = draw_colour(0xffffff, 1);
      }
    for (int i = 0; i < 4; i++)
      draw_segment(&c, x[i] * g, y[i] * g, x[i + 1] * g, y[i + 1] * g, 1.2 * g,
                   draw_colour(0, 1));
  }
  server->menu.pointer = on ? w : 0;
  panel->pointer(panel, c.pixels, on ? w : 0, on ? h : 0,
                 (int)lround(server->pointer.x - u),
                 (int)lround(server->pointer.y - u), k);
  free(c.pixels);
}

void menu_destroy(struct server *server) {
  struct menu_state *menu = &server->menu;
  struct wl_event_source **const timers[] = {
      &menu->idle_timer, &menu->hold_timer, &menu->note_timer,
      &menu->wait_timer, &menu->spare_timer};
  for (size_t i = 0; i < sizeof(timers) / sizeof(timers[0]); i++) {
    if (*timers[i])
      wl_event_source_remove(*timers[i]);
    *timers[i] = NULL;
  }
  forget_page(menu);
}

void server_brightness(struct server *server, int percent) {
  if (percent < 0 || percent > 100)
    return;
  server->menu.brightness = percent;
  /* It answers before ask() returns, and not always with what was asked. */
  server->menu.waits &= ~(1u << SET_BRIGHTNESS);
  changed(server);
}

void server_monitor(struct server *server, bool plugged, bool on) {
  struct menu_state *menu = &server->menu;
  if (menu->moving && on != menu->on)
    say(server,
        on ? "The desktop is on the monitor" : "The desktop is on the phone");
  menu->moving = menu->moving && on == menu->on;
  menu->plugged = plugged;
  menu->on = on;
  changed(server);
}

void server_takeover(struct server *server, bool on) {
  server->menu.takeover = on;
  changed(server);
}

void server_hinted(struct server *server, bool hinted) {
  server->menu.hinted = hinted;
}

void server_turns(struct server *server, int barred) {
  if (barred < 0 || barred >= TURNS_ALL)
    return;
  server->menu.barred = barred;
  changed(server);
}

void server_auto(struct server *server, bool on) {
  server->menu.follow = on;
  changed(server);
}

void server_rates(struct server *server, const int *rates, int count) {
  if (count < 0 || count > RATES_MOST)
    return;
  for (int i = 0; i < count; i++)
    server->menu.rates[i] = rates[i];
  server->menu.rate_count = count;
  changed(server);
}

void server_menu_place(struct server *server, int place) {
  if (place < 0 || place >= 2000)
    return;
  server->menu.left = place < 1000;
  server->menu.place = place % 1000;
  server->menu.placed = true;
  menu_draw(server);
}

/* Held still long enough: the handle can be moved. */
static int hold(void *data) {
  struct server *server = data;
  struct menu_state *menu = &server->menu;
  if (menu->handle && menu->phase == PRESSED) {
    double bx, by;
    handle_middle(server, &bx, &by);
    menu->phase = ARMED;
    menu->ready = false;
    menu->press_x = menu->last_x;
    menu->press_y = menu->last_y;
    menu->grab_x = bx - menu->last_x;
    menu->grab_y = by - menu->last_y;
    menu_draw(server);
  }
  return 0;
}

/* What is at x, y, which are the panel's, of the page as it is drawn. */
static const struct menu_item *item_at(const struct server *server, double x,
                                       double y) {
  const struct panel *panel = server->panel;
  int width, height;
  glass_size(panel, &width, &height);
  const double u = menu_u(width, height) / density(panel);
  return menu_item_at(server->menu.items, server->menu.count, x / u, y / u);
}

bool menu_at(const struct server *server, double x, double y) {
  const struct panel *panel = server->panel;
  if (!panel->menu || !panel->button || !server->shown)
    return false;
  if (server->menu.open) /* beside the page's things too: that goes back */
    return true;
  double bx, by;
  handle_middle(server, &bx, &by);
  return menu_on_handle(panel->width, panel->height, bx, by, x, y);
}

bool menu_covers(const struct server *server, double x, double y) {
  return server->shown && server->panel->menu && server->menu.open &&
         (!server->menu.alone || item_at(server, x, y));
}

bool menu_hides(const struct server *server) {
  const struct menu_state *menu = &server->menu;
  return menu->given && menu->opaque && !menu->hidden;
}

static void ask(struct server *server, int kind, int value) {
  if (server->events.setting)
    server->events.setting(server->events.data, kind, value);
}

/* What is shown is not what there is: it did not work. */
static int unanswered(void *data) {
  struct server *server = data;
  struct menu_state *menu = &server->menu;
  for (int s = 0; s < MENU_SETTINGS; s++)
    if (menu->waits >> s & 1 && value_of(server, s) != menu->asked[s])
      server_log("the menu's setting %d was asked to be %d, and is %d after "
                 "%d ms",
                 s, menu->asked[s], value_of(server, s), ANSWER_MS);
  menu->waits = 0;
  menu_draw(server);
  return 0;
}

/* After the touch packet, and after the picture of it: a setting changed at
 * once, as on the fake panel, would lift fingers in the middle of reading
 * them. */
static void act(void *data) {
  struct server *server = data;
  struct menu_state *menu = &server->menu;
  static const int kinds[MENU_SETTINGS] = {
      [SET_ZOOM] = CONTROL_ZOOM,        [SET_BRIGHTNESS] = CONTROL_BRIGHTNESS,
      [SET_REFRESH] = CONTROL_REFRESH,  [SET_CAMERA] = CONTROL_CUTOUT,
      [SET_TURN] = CONTROL_TURN,        [SET_AUTO] = CONTROL_AUTO,
      [SET_DIRECTIONS] = CONTROL_TURNS, [SET_TOUCH] = CONTROL_TOUCHPAD,
      [SET_SPEED] = CONTROL_MOUSE};
  const uint32_t asking = menu->asking;
  menu->asking = 0;
  for (int s = 0; s < MENU_SETTINGS; s++) {
    if (!(asking >> s & 1))
      continue;
    if (s == SET_KEYBOARD) {
      osk_show(server, menu->asked[s]);
      menu->waits &= ~(1u << s);
    } else if (s == SET_MOVE) {
      menu->moving = true;
      if (server->events.move)
        server->events.move(server->events.data);
    } else if (s == SET_LEAVE) {
      if (server->events.leave)
        server->events.leave(server->events.data);
    } else {
      ask(server, kinds[s], menu->asked[s]);
    }
  }
}

static void later(struct server *server, int setting) {
  if (server->menu.asking ||
      wl_event_loop_add_idle(server->loop, act, server) != NULL)
    server->menu.asking |= 1u << setting;
}

/* All of the page again, or nothing of it: no desktop left to tap. */
static void step_back(struct menu_state *menu, bool open) {
  menu->alone = SET_NONE;
  menu->note = NULL;
  menu->open = open;
}
/* The rest of the page goes, and the desktop is seen behind this one. */
static void step_aside(struct server *server, int setting) {
  if (!server->menu.alone && !server->menu.hinted)
    say(server, "Tap the desktop to go back");
  server->menu.alone = setting;
}

static void set(struct server *server, int setting, int value) {
  struct menu_state *menu = &server->menu;
  if (menu_steps_aside(setting))
    step_aside(server, setting);
  if ((menu->waits >> setting & 1 ? menu->asked[setting]
                                  : value_of(server, setting)) == value)
    return;
  menu->asked[setting] = value;
  menu->waits |= 1u << setting;
  timer(server, &menu->wait_timer, unanswered, ANSWER_MS);
  later(server, setting);
}

/* A tap on what changes a value, or shows another page, does that when the
 * finger lands: it rests 60 to 100 ms, longer than all else here takes. One
 * more tap undoes it. The rest waits for the lift, where it can be thought
 * better of. */
static bool landed(struct server *server, const struct menu_item *item) {
  struct menu_state *menu = &server->menu;
  if (item->kind == ITEM_TAB) {
    menu->tab = item->value;
    step_back(menu, true);
    return true;
  }
  if (item->kind != ITEM_LESS && item->kind != ITEM_MORE &&
      item->kind != ITEM_STEP)
    return false;
  struct menu_view view;
  view_of(server, &view);
  if (item->off) {
    if (item->setting == SET_TURN)
      say(server, "No other direction is allowed");
  } else {
    set(server, item->setting,
        item->kind == ITEM_STEP
            ? item->value
            : menu_next(&view, item->setting, item->kind == ITEM_MORE));
  }
  return true;
}

static void lifted(struct server *server, const struct menu_item *item) {
  struct menu_state *menu = &server->menu;
  const int s = item->setting;
  if (item->kind == ITEM_CLOSE) {
    step_back(menu, false);
  } else if (item->kind == ITEM_NAME) { /* only a look, and back */
    if (menu->alone == s)
      step_back(menu, true);
    else
      step_aside(server, s);
  } else if (item->kind == ITEM_SWITCH) {
    set(server, s, !item->lit);
  } else if (item->kind == ITEM_CHOICE) {
    set(server, s, item->value);
    if (s == SET_KEYBOARD) /* it is typed on now */
      step_back(menu, false);
  } else if (item->kind == ITEM_DIRECTION) {
    struct menu_view view;
    view_of(server, &view);
    const int barred = view.values[s] ^ 1 << item->value;
    if (barred == TURNS_ALL)
      say(server, "One direction has to stay");
    else
      set(server, s, barred);
  } else if (item->kind == ITEM_BUTTON) {
    step_back(menu, false);
    later(server, s);
  }
}

bool menu_wants(struct server *server, double x, double y) {
  if (!menu_at(server, x, y))
    return false;
  struct menu_state *menu = &server->menu;
  menu->press_x = menu->last_x = x;
  menu->press_y = menu->last_y = y;
  menu->touched = true;
  menu->handle = !menu->open;
  memset(&menu->down, 0, sizeof(menu->down));
  if (menu->handle) {
    menu->phase = PRESSED;
    menu->alone = SET_NONE;
    timer(server, &menu->hold_timer, hold, MENU_HOLD_MS);
    /* All of it is ready when the finger lifts. */
    menu->ready = true;
  } else {
    const struct menu_item *item = item_at(server, x, y);
    if (item) {
      menu->down = *item;
      if (landed(server, item))
        menu->down.kind = ITEM_NONE;
    }
    menu->phase = item ? DONE : PRESSED; /* beside it all: back, on the lift */
  }
  awake(server);
  menu_draw(server);
  return true;
}

static void stop_hold(struct server *server) {
  if (server->menu.hold_timer)
    wl_event_source_timer_update(server->menu.hold_timer, 0);
}

static void let_go(struct server *server) {
  stop_hold(server);
  server->menu.phase = DONE;
  server->menu.touched = false;
  server->menu.handle = server->menu.ready = false;
  server->menu.down.kind = ITEM_NONE;
  menu_draw(server);
}

void menu_cancel(struct server *server) { let_go(server); }

/* A finger that went down on the handle: a tap or an inward swipe opens the
 * menu, a finger held still can move it, anything else is let go of. */
static void handle_finger(struct server *server, bool down, double x,
                          double y) {
  struct panel *panel = server->panel;
  struct menu_state *menu = &server->menu;
  const double u = u_of(panel);
  const double dx = x - menu->press_x, dy = y - menu->press_y;
  const bool moved = hypot(dx, dy) > MENU_SLOP * u;
  const double in = menu->left ? dx : -dx; /* toward the middle */
  switch (menu->phase) {
  case PRESSED:
    if ((!down && !moved) ||
        (down && in >= MENU_SWIPE * u && in >= 1.5 * fabs(dy))) {
      menu->open = true;
      let_go(server);
    } else if (moved) { /* along the edge, or out: not for us */
      stop_hold(server);
      menu->phase = DONE;
      menu->ready = false;
      menu_draw(server);
    }
    break;
  case ARMED:
    if (moved) {
      menu->phase = MOVING;
      draw_handle(server);
    }
    break;
  case MOVING: {
    const double e = MENU_EDGE * u;
    double top, bottom;
    menu_handle_range(panel->width, panel->height, osk_height(server), &top,
                      &bottom);
    const double gx = fmin(fmax(x + menu->grab_x, e + 8 * u),
                           panel->width - e - 8 * u),
                 gy = fmin(fmax(y + menu->grab_y, top), bottom);
    if (down) { /* only the layer moves, nothing is drawn */
      put_handle(server, NULL, menu->look[0], menu->look[1], true, gx, gy);
      break;
    }
    menu->left = gx < panel->width / 2.0;
    menu->place = (int)fmin(lround((gy - top) / (bottom - top) * 1000), 999);
    menu->placed = true;
    ask(server, CONTROL_BUTTON, menu->place + (menu->left ? 0 : 1000));
    break;
  }
  case DONE:
    break;
  }
  if (!down && menu->handle)
    let_go(server);
}

void menu_finger(struct server *server, bool down, double x, double y) {
  struct menu_state *menu = &server->menu;
  menu->last_x = x;
  menu->last_y = y;
  menu->touched = down;
  awake(server);
  if (menu->handle) {
    handle_finger(server, down, x, y);
    return;
  }
  if (down)
    return;
  const struct menu_item *item = menu->open ? item_at(server, x, y) : NULL,
                         was = menu->down;
  menu->down.kind = ITEM_NONE;
  if (was.kind && item && item->kind == was.kind &&
      item->setting == was.setting && item->value == was.value) {
    lifted(server, item);
  } else if (menu->phase == PRESSED && !item) { /* one step back */
    if (menu->alone && !menu->hinted) {
      menu->hinted = true;
      ask(server, CONTROL_HINTED, 1);
    }
    step_back(menu, menu->alone != SET_NONE);
  }
  menu->phase = DONE;
  menu_draw(server);
}
