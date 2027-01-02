/* Copyright (C) 2026 ravindu644 <droidcasts@protonmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later */
/* Zygone's own keyboard, for a guest that has none: a phone's four rows under a
 * strip of the keys a terminal needs most, docked at the bottom, with the
 * guest's windows made shorter to stay above it. A key goes down through
 * keyboard_key(), as a plugged-in keyboard's does, so the client reads it with
 * the keymap it was given. The design: docs/research/osk.md.
 *
 * shortcut: one layout, US. A layout is this file's tables and the keymap
 * keyboard.c sends; another needs both, and a choice in the menu. */
#include "osk.h"

#include "draw.h"
#include "internal.h"
#include "menu.h"

#include <linux/input-event-codes.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

/* The menu's greys. */
#define INK 0xe9edf2u
#define KEY 0x2a2f38u
#define LABEL 0x9aa3b2u

enum layer { LETTERS, PAGE1, PAGE2, FN };
enum does { TYPE, TO_PAGE1, TO_PAGE2, TO_LETTERS, TO_FN, HIDE };
enum glyph { NO_GLYPH, LEFT, RIGHT, UP, DOWN, SHIFT, BKSP, ENTER, HIDDEN };
enum { PLUS_SHIFT = 1, LETTER = 2 }; /* flags */
enum { OFF, ONCE, LOCKED };          /* a modifier */

struct osk_key {
  const char *label, *shifted; /* shifted NULL: the same */
  uint16_t code;
  uint8_t flags, does, glyph;
};

/* A character, what Shift makes of it, and its key. */
#define K(label, shifted, code) {label, shifted, code, 0, TYPE, NO_GLYPH}
/* One the US keymap types with Shift: the key wraps its own Shift. */
#define S(label, code) {label, NULL, code, PLUS_SHIFT, TYPE, NO_GLYPH}
#define L(label, upper, code) {label, upper, code, LETTER, TYPE, NO_GLYPH}
#define WORD(label, code) {label, NULL, code, 0, TYPE, NO_GLYPH}
#define DRAWN(glyph, code) {"", NULL, code, 0, TYPE, glyph}
#define GO(label, does) {label, NULL, 0, 0, does, NO_GLYPH}

static const struct osk_key strip[] = {
    WORD("Esc", KEY_ESC),       WORD("Tab", KEY_TAB),
    WORD("Ctrl", KEY_LEFTCTRL), WORD("Alt", KEY_LEFTALT),
    S("|", KEY_BACKSLASH),      K("-", "_", KEY_MINUS),
    DRAWN(LEFT, KEY_LEFT),      DRAWN(DOWN, KEY_DOWN), /* as h j k l */
    DRAWN(UP, KEY_UP),          DRAWN(RIGHT, KEY_RIGHT)};
static const struct osk_key qwerty[] = {L("q", "Q", KEY_Q), L("w", "W", KEY_W),
                                        L("e", "E", KEY_E), L("r", "R", KEY_R),
                                        L("t", "T", KEY_T), L("y", "Y", KEY_Y),
                                        L("u", "U", KEY_U), L("i", "I", KEY_I),
                                        L("o", "O", KEY_O), L("p", "P", KEY_P)};
static const struct osk_key asdf[] = {
    L("a", "A", KEY_A), L("s", "S", KEY_S), L("d", "D", KEY_D),
    L("f", "F", KEY_F), L("g", "G", KEY_G), L("h", "H", KEY_H),
    L("j", "J", KEY_J), L("k", "K", KEY_K), L("l", "L", KEY_L)};
static const struct osk_key zxcv[] = {
    DRAWN(SHIFT, KEY_LEFTSHIFT), L("z", "Z", KEY_Z),
    L("x", "X", KEY_X),          L("c", "C", KEY_C),
    L("v", "V", KEY_V),          L("b", "B", KEY_B),
    L("n", "N", KEY_N),          L("m", "M", KEY_M),
    DRAWN(BKSP, KEY_BACKSPACE)};
/* The bottom row of every layer but its first key. */
#define BOTTOM_REST                                                            \
  GO("Fn", TO_FN), {"", NULL, 0, 0, HIDE, HIDDEN},                             \
      WORD("English (US)", KEY_SPACE), K(".", ">", KEY_DOT),                   \
      K("/", "?", KEY_SLASH), DRAWN(ENTER, KEY_ENTER)
static const struct osk_key bottom_letters[] = {GO("?123", TO_PAGE1),
                                                BOTTOM_REST};
static const struct osk_key bottom_others[] = {GO("ABC", TO_LETTERS),
                                               BOTTOM_REST};
static const struct osk_key digits[] = {K("1", "!", KEY_1), K("2", "@", KEY_2),
                                        K("3", "#", KEY_3), K("4", "$", KEY_4),
                                        K("5", "%", KEY_5), K("6", "^", KEY_6),
                                        K("7", "&", KEY_7), K("8", "*", KEY_8),
                                        K("9", "(", KEY_9), K("0", ")", KEY_0)};
/* The symbols a shell types most, then the rest. */
static const struct osk_key symbols1[] = {
    S("@", KEY_2), S("#", KEY_3),
    S("$", KEY_4), S("~", KEY_GRAVE),
    S("&", KEY_7), K("=", "+", KEY_EQUAL),
    S("!", KEY_1), S("(", KEY_9),
    S(")", KEY_0), K("\\", "|", KEY_BACKSLASH)};
static const struct osk_key symbols2[] = {S("{", KEY_LEFTBRACE),
                                          S("}", KEY_RIGHTBRACE),
                                          K("[", "{", KEY_LEFTBRACE),
                                          K("]", "}", KEY_RIGHTBRACE),
                                          S("+", KEY_EQUAL),
                                          S("%", KEY_5),
                                          S("^", KEY_6),
                                          K(",", "<", KEY_COMMA),
                                          S("?", KEY_SLASH),
                                          K("`", "~", KEY_GRAVE)};
/* Both pages' third row, which stays: only the page key differs. */
#define QUOTES                                                                 \
  S("*", KEY_8), S("\"", KEY_APOSTROPHE), K("'", "\"", KEY_APOSTROPHE),        \
      S(":", KEY_SEMICOLON), K(";", ":", KEY_SEMICOLON), S("<", KEY_COMMA),    \
      S(">", KEY_DOT), DRAWN(BKSP, KEY_BACKSPACE)
static const struct osk_key quotes1[] = {GO("1/2", TO_PAGE2), QUOTES};
static const struct osk_key quotes2[] = {GO("2/2", TO_PAGE1), QUOTES};
static const struct osk_key f1[] = {WORD("F1", KEY_F1), WORD("F2", KEY_F2),
                                    WORD("F3", KEY_F3), WORD("F4", KEY_F4),
                                    WORD("F5", KEY_F5), WORD("F6", KEY_F6),
                                    WORD("F7", KEY_F7), WORD("F8", KEY_F8),
                                    WORD("F9", KEY_F9), WORD("F10", KEY_F10)};
static const struct osk_key f11[] = {
    WORD("F11", KEY_F11),        WORD("F12", KEY_F12),
    WORD("Super", KEY_LEFTMETA), WORD("Ins", KEY_INSERT),
    WORD("Del", KEY_DELETE),     WORD("PrtSc", KEY_SYSRQ),
    WORD("Menu", KEY_COMPOSE)};
static const struct osk_key nav[] = {
    DRAWN(SHIFT, KEY_LEFTSHIFT), WORD("Home", KEY_HOME),
    WORD("End", KEY_END),        WORD("PgUp", KEY_PAGEUP),
    WORD("PgDn", KEY_PAGEDOWN),  DRAWN(BKSP, KEY_BACKSPACE)};

struct row {
  enum osk_row kind;
  int count;
  const struct osk_key *keys;
};
static const struct row layers[][OSK_ROWS] = {
    [LETTERS] = {{OSK_TEN, 10, strip},
                 {OSK_TEN, 10, qwerty},
                 {OSK_STAGGER, 9, asdf},
                 {OSK_SHIFT, 9, zxcv},
                 {OSK_BOTTOM, 7, bottom_letters}},
    [PAGE1] = {{OSK_TEN, 10, strip},
               {OSK_TEN, 10, digits},
               {OSK_TEN, 10, symbols1},
               {OSK_SHIFT, 9, quotes1},
               {OSK_BOTTOM, 7, bottom_others}},
    [PAGE2] = {{OSK_TEN, 10, strip},
               {OSK_TEN, 10, digits},
               {OSK_TEN, 10, symbols2},
               {OSK_SHIFT, 9, quotes2},
               {OSK_BOTTOM, 7, bottom_others}},
    [FN] = {{OSK_TEN, 10, strip},
            {OSK_TEN, 10, f1},
            {OSK_FN_TOP, 7, f11},
            {OSK_FN_NAV, 6, nav},
            {OSK_BOTTOM, 7, bottom_others}}};

_Static_assert(sizeof(layers) / sizeof(layers[0]) == OSK_LAYERS,
               "a kept picture for each layer");

/* Shift, Ctrl, Alt, Super: server->osk.mods in this order. */
static const uint16_t modifier_keys[] = {KEY_LEFTSHIFT, KEY_LEFTCTRL,
                                         KEY_LEFTALT, KEY_LEFTMETA};
#define MODS 4

static int modifier(const struct osk_key *key) {
  for (int m = 0; key->does == TYPE && m < MODS; m++)
    if (key->code == modifier_keys[m])
      return m;
  return -1;
}

static double u_of(const struct panel *panel) {
  return menu_u(panel->width, panel->height);
}

static struct osk_grid grid_of(const struct panel *panel) {
  (void)panel;
  return osk_grid(OSK_FLOAT_W, false);
}

int osk_height(const struct server *server) {
  (void)server;
  return 0; /* a floating card does not shorten the guest's windows */
}

/* What a key shows now: Shift once shifts every label, Caps Lock the letters.
 */
static int utf8_count(const char *s) {
  int n = 0;
  while (*s) {
    const unsigned char c = (unsigned char)*s;
    s += c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : 4;
    n++;
  }
  return n;
}

static const char *label_of(const struct server *server,
                            const struct osk_key *key) {
  const int shift = server->osk.mods[0];
  const bool up = key->shifted &&
                  (shift == ONCE || (shift == LOCKED && key->flags & LETTER));
  return up ? key->shifted : key->label;
}

/* A glyph on a 24 by 24 grid, its box's top left at x, y. */
static void glyph(const struct canvas *c, enum glyph which, double x, double y,
                  double box, uint32_t ink) {
  const double s = box / 24;
#define LINE(x0, y0, x1, y1, w)                                                \
  draw_segment(c, x + (x0) * s, y + (y0) * s, x + (x1) * s, y + (y1) * s,      \
               (w) * s, ink)
  switch (which) {
  case LEFT:
    LINE(19, 12, 5, 12, 2);
    LINE(11, 6, 5, 12, 2);
    LINE(5, 12, 11, 18, 2);
    break;
  case RIGHT:
    LINE(5, 12, 19, 12, 2);
    LINE(13, 6, 19, 12, 2);
    LINE(19, 12, 13, 18, 2);
    break;
  case UP:
    LINE(12, 19, 12, 5, 2);
    LINE(6, 11, 12, 5, 2);
    LINE(12, 5, 18, 11, 2);
    break;
  case DOWN:
    LINE(12, 5, 12, 19, 2);
    LINE(6, 13, 12, 19, 2);
    LINE(12, 19, 18, 13, 2);
    break;
  case SHIFT: { /* an arrow's outline, as a closed line */
    static const double p[][2] = {{12, 3.5}, {20.5, 12}, {16, 12}, {16, 20},
                                  {8, 20},   {8, 12},    {3.5, 12}};
    for (int i = 0; i < 7; i++)
      LINE(p[i][0], p[i][1], p[(i + 1) % 7][0], p[(i + 1) % 7][1], 1.75);
    break;
  }
  case BKSP: {
    static const double p[][2] = {{8, 5}, {21, 5}, {21, 19}, {8, 19}, {2, 12}};
    for (int i = 0; i < 5; i++)
      LINE(p[i][0], p[i][1], p[(i + 1) % 5][0], p[(i + 1) % 5][1], 1.75);
    LINE(12, 9.5, 17, 14.5, 1.75);
    LINE(17, 9.5, 12, 14.5, 1.75);
    break;
  }
  case ENTER:
    LINE(19, 5, 19, 13, 2);
    LINE(19, 13, 5, 13, 2);
    LINE(9, 9, 5, 13, 2);
    LINE(5, 13, 9, 17, 2);
    break;
  case HIDDEN: /* a keyboard, and a chevron under it */
    draw_round_frame(c, x + 1.125 * s, y + 2.125 * s, 21.75 * s, 13.75 * s,
                     2.875 * s, 1.75 * s, ink);
    for (int i = 0; i < 4; i++)
      draw_circle(c, x + (6 + 4 * i) * s, y + 7 * s, s, ink);
    LINE(8, 11, 16, 11, 2);
    LINE(9, 18.5, 12, 21.5, 1.75);
    LINE(12, 21.5, 15, 18.5, 1.75);
    break;
  case NO_GLYPH:
    break;
  }
#undef LINE
}

static bool held_by_a_finger(const struct server *server,
                             const struct osk_key *key) {
  for (int i = 0; i < MAX_FINGERS; i++)
    if (server->osk.fingers[i].key == key)
      return true;
  return false;
}

/* One key, its box x, y, w, h in u, drawn at s pixels to the u. */
static void draw_key(const struct canvas *c, const struct server *server,
                     const struct osk_key *key, enum osk_row kind, bool pressed,
                     double x, double y, double w, double h, double s) {
  const int m = modifier(key), state = m >= 0 ? server->osk.mods[m] : OFF;
  const bool lit = pressed || state == LOCKED ||
                   (key->does == TO_FN && server->osk.layer == FN);
  const uint32_t ink = draw_colour(lit ? 0 : INK, 1);
  draw_round_rect(c, x * s, y * s, w * s, h * s, 8 * s,
                  draw_colour(lit ? INK : KEY, 1));
  if (state == ONCE && !pressed)
    draw_round_frame(c, x * s, y * s, w * s, h * s, 8 * s, 1.5 * s, ink);
  if (state == LOCKED) /* the same said again, for who cannot tell greys */
    draw_round_rect(c, (x + w / 2 - 7) * s, (y + h - 7) * s, 14 * s, 3 * s,
                    1.5 * s, draw_colour(0, 1));
  const double cx = x + w / 2, cy = y + h / 2;
  if (key->glyph) {
    const double box =
        key->glyph == BKSP ? 22
        : key->glyph == SHIFT || key->glyph == ENTER || key->glyph == HIDDEN
            ? 20
            : 18;
    glyph(c, key->glyph, (cx - box / 2) * s, (cy - box / 2) * s, box * s, ink);
  } else {
    const char *label = label_of(server, key);
    const int n = utf8_count(label);
    const double size = key->code == KEY_SPACE ? 11
                        : n == 1               ? 18
                        : kind == OSK_FN_NAV   ? 12
                                               : 13;
    draw_text(c, cx * s, cy * s, size * s, (w - 4) * s,
              key->code == KEY_SPACE && !lit ? draw_colour(LABEL, 1) : ink,
              label);
  }
}

/* The sheet's own colour in a box, whatever was there. */
static void ground(const struct canvas *c, double x, double y, double w,
                   double h) {
  const uint32_t sheet = draw_colour(0x12151a, 1);
  const int x1 = (int)fmax(floor(x) - 1, 0), y1 = (int)fmax(floor(y) - 1, 0),
            x2 = (int)fmin(ceil(x + w) + 1, c->width),
            y2 = (int)fmin(ceil(y + h) + 1, c->height);
  for (int py = y1; py < y2; py++)
    for (int px = x1; px < x2; px++)
      c->pixels[(size_t)py * (size_t)c->width + (size_t)px] = sheet;
}

/* The layer's keys, or only those under a finger, in place of the others. */
static void draw_keys(const struct canvas *c, const struct server *server,
                      const struct osk_grid *g, double s, bool pressed) {
  const struct row *rows = layers[server->osk.layer];
  for (int r = 0; r < OSK_ROWS; r++)
    for (int i = 0; i < rows[r].count; i++) {
      const struct osk_key *key = &rows[r].keys[i];
      if (pressed && !held_by_a_finger(server, key))
        continue;
      double x, w;
      osk_slot(g, rows[r].kind, i, &x, &w);
      if (pressed)
        ground(c, x * s, (g->top[r] + OSK_Y0) * s, w * s, g->tall[r] * s);
      draw_key(c, server, key, rows[r].kind, pressed, x, g->top[r] + OSK_Y0, w,
               g->tall[r], s);
    }
}

void osk_forget(struct server *server) {
  for (int i = 0; i < OSK_LAYERS; i++) {
    free(server->osk.base[i].picture.pixels);
    server->osk.base[i].picture = (struct canvas){0};
  }
  free(server->osk.frame.pixels);
  server->osk.frame = (struct canvas){0};
}

/* Drawn whole for each touch, the keyboard took 21 ms on the A16 and 38 on the
 * A01, and the guest's frames waited. So did a tap on ?123 while only one layer
 * was kept: 30 ms on the S10. NULL when there is no memory. */
static const uint32_t *base_of(struct server *server, int width, int height,
                               const struct osk_grid *g, double s) {
  struct osk *osk = &server->osk;
  const int layer = osk->layer;
  struct canvas *c = &osk->base[layer].picture;
  if (c->pixels && c->width == width && c->height == height &&
      osk->base[layer].s == s &&
      memcmp(osk->base[layer].mods, osk->mods, sizeof(osk->mods)) == 0 &&
      osk->base[layer].serial == osk->serial)
    return c->pixels;
  free(c->pixels);
  *c =
      (struct canvas){calloc((size_t)width * (size_t)height, 4), width, height};
  if (!c->pixels)
    return NULL;
  draw_round_rect(c, 0, 0, width, height, 14 * s, draw_colour(0x12151a, 1));
  draw_round_frame(c, 0, 0, width, height, 14 * s, 1.2 * s,
                   draw_colour(0x394150, 1));
  draw_round_rect(c, (OSK_FLOAT_W / 2 - 22) * s, (OSK_DRAG_H / 2 - 2) * s,
                  44 * s, 4 * s, 2 * s, draw_colour(0x5d6675, 1));
  draw_keys(c, server, g, s, false);
  osk->base[layer].s = s;
  memcpy(osk->base[layer].mods, osk->mods, sizeof(osk->mods));
  osk->base[layer].serial = osk->serial;
  return c->pixels;
}

void osk_draw(struct server *server) {
  struct panel *panel = server->panel;
  if (!panel->keyboard)
    return;
  struct osk *osk = &server->osk;
  if (!server->shown || !osk->shown) {
    osk_forget(server);
    panel->keyboard(panel, NULL, 0, 0, 0, 0, 1);
    return;
  }
  const double u = u_of(panel),
               k = (panel->zoom > 0 ? panel->zoom : 100) / 100.0, s = u * k;
  const double pu = panel->width / u, pv = panel->height / u;
  if (!osk->placed) {
    osk->placed = true;
    osk->x = (pu - OSK_FLOAT_W) / 2;
    osk->y = pv - OSK_TOTAL_H - 8;
  }
  if (osk->x < 0)
    osk->x = 0;
  if (osk->y < 0)
    osk->y = 0;
  if (pu > OSK_FLOAT_W && osk->x > pu - OSK_FLOAT_W)
    osk->x = pu - OSK_FLOAT_W;
  if (pv > OSK_TOTAL_H && osk->y > pv - OSK_TOTAL_H)
    osk->y = pv - OSK_TOTAL_H;
  const struct osk_grid g = grid_of(panel);
  const int width = (int)lround(OSK_FLOAT_W * s),
            height = (int)ceil(OSK_TOTAL_H * s), px = (int)lround(osk->x * u),
            py = (int)lround(osk->y * u);
  const uint32_t *base = base_of(server, width, height, &g, s);
  if (!base)
    return;
  bool held = false;
  for (int i = 0; i < MAX_FINGERS; i++)
    held |= osk->fingers[i].key != NULL;
  if (!held) {
    panel->keyboard(panel, base, width, height, px, py, k);
    return;
  }
  if (!canvas_size(&osk->frame, width, height))
    return;
  const struct canvas c = osk->frame;
  memcpy(c.pixels, base, (size_t)width * (size_t)height * 4);
  draw_keys(&c, server, &g, s, true);
  const struct row *rows = layers[osk->layer];
  for (int i = 0; i < MAX_FINGERS; i++) {
    const struct osk_key *key = osk->fingers[i].key;
    const int r = osk->fingers[i].row;
    if (!key || r == 0 || key->does != TYPE || key->glyph ||
        key->code == KEY_SPACE || utf8_count(label_of(server, key)) != 1 ||
        osk->fingers[i].layer != osk->layer)
      continue;
    double x, w;
    osk_slot(&g, rows[r].kind, osk->fingers[i].col, &x, &w);
    const double bx = fmin(fmax(x + w / 2 - 22, 4), g.width - 48),
                 by = g.top[r] + OSK_Y0 - 30;
    draw_round_rect(&c, bx * s, by * s, 44 * s, 48 * s, 10 * s,
                    draw_colour(INK, 1));
    draw_text(&c, (bx + 22) * s, (by + 24) * s, 24 * s, 40 * s,
              draw_colour(0, 1), label_of(server, key));
  }
  panel->keyboard(panel, c.pixels, width, height, px, py, k);
}

/* Taps move a modifier off, once, locked, off. Once and locked hold its key
 * down for the client, as a finger on a real one would; locked Shift is Caps
 * Lock instead, which changes only the letters. */
static void cycle(struct server *server, int m) {
  int *state = &server->osk.mods[m];
  const uint16_t code = modifier_keys[m];
  if (*state == OFF) {
    server->osk.spent[m] = false;
    keyboard_key(server, code, true);
  } else if (*state == ONCE && code == KEY_LEFTSHIFT) {
    keyboard_key(server, code, false);
    keyboard_caps(server, true);
  } else if (*state == LOCKED) {
    if (code == KEY_LEFTSHIFT)
      keyboard_caps(server, false);
    else
      keyboard_key(server, code, false);
  }
  *state = (*state + 1) % 3;
}

/* Those that were once and had their key are off: as it lifts, or as the next
 * goes down before that, or Ctrl, C and a quick D would be Ctrl+D too. One
 * tapped while an older key was still down waits for its own. */
static void drop_once(struct server *server) {
  for (int m = 0; m < MODS; m++)
    if (server->osk.mods[m] == ONCE && server->osk.spent[m]) {
      keyboard_key(server, modifier_keys[m], false);
      server->osk.mods[m] = OFF;
    }
}

/* The Shift that a key such as ~ brought is its alone: a finger still on it
 * must not make the next key's / a ?. */
static void end_own_shift(struct server *server) {
  for (int i = 0; i < MAX_FINGERS; i++)
    if (server->osk.fingers[i].shift) {
      server->osk.fingers[i].shift = false;
      keyboard_key(server, KEY_LEFTSHIFT, false);
    }
}

static void to_layer(struct server *server, int finger,
                     const struct osk_key *key) {
  struct osk *osk = &server->osk;
  int next = key->does == TO_PAGE1   ? PAGE1
             : key->does == TO_PAGE2 ? PAGE2
             : key->does == TO_FN    ? FN
                                     : LETTERS;
  if (next == FN && osk->layer == FN) /* Fn again: back */
    next = osk->fn_from;
  else if (next == FN)
    osk->fn_from = osk->layer;
  if (!osk->holder) { /* held, it is that layer for the keys tapped meanwhile */
    osk->holder = finger + 1;
    osk->held_from = osk->layer;
    osk->used = false;
  }
  osk->layer = next;
}

static void press(struct server *server, int finger, int r, int i) {
  struct osk *osk = &server->osk;
  const struct osk_key *key = &layers[osk->layer][r].keys[i];
  if (osk->holder && osk->holder != finger + 1)
    osk->used = true;
  osk->fingers[finger].key = key;
  osk->fingers[finger].layer = osk->layer;
  osk->fingers[finger].row = r;
  osk->fingers[finger].col = i;
  if (key->does == TYPE)
    end_own_shift(server);
  const int m = modifier(key);
  if (key->does == HIDE) {
    /* on the lift */
  } else if (key->does != TYPE) {
    to_layer(server, finger, key);
  } else if (m >= 0) {
    cycle(server, m);
  } else {
    drop_once(server);
    /* Caps Lock is not Shift: | needs it then too. */
    if (key->flags & PLUS_SHIFT && osk->mods[0] != ONCE) {
      keyboard_key(server, KEY_LEFTSHIFT, true);
      osk->fingers[finger].shift = true;
    }
    keyboard_key(server, key->code, true);
    memset(osk->spent, true, sizeof(osk->spent));
  }
}

static void lift(struct server *server, int finger) {
  struct osk *osk = &server->osk;
  const struct osk_key *key = osk->fingers[finger].key;
  osk->fingers[finger].key = NULL;
  if (!key)
    return;
  if (key->does == HIDE) {
    osk_show(server, false);
    return;
  }
  if (key->does != TYPE) {
    if (osk->holder == finger + 1) {
      if (osk->used) /* held for the keys tapped meanwhile: back */
        osk->layer = osk->held_from;
      osk->holder = 0;
    }
  } else if (modifier(key) < 0) {
    keyboard_key(server, key->code, false);
    if (osk->fingers[finger].shift)
      keyboard_key(server, KEY_LEFTSHIFT, false);
    osk->fingers[finger].shift = false;
    drop_once(server);
  }
}

bool osk_wants(struct server *server, int finger, double x, double y) {
  const struct panel *panel = server->panel;
  struct osk *osk = &server->osk;
  if (!osk->shown || finger < 0 || finger >= MAX_FINGERS)
    return false;
  if (!osk_at(server, x, y))
    return false;
  const double u = u_of(panel);
  const double lx = x / u - osk->x, ly = y / u - osk->y;
  if (ly < OSK_DRAG_H) {
    osk->dragging = true;
    osk->drag_finger = finger;
    osk->drag_last_x = x;
    osk->drag_last_y = y;
    return true;
  }
  const struct osk_grid g = grid_of(panel);
  const double ky = ly - OSK_Y0;
  int r = 0;
  while (r < OSK_ROWS - 1 && ky >= (g.top[r] + g.tall[r] + g.top[r + 1]) / 2)
    r++;
  const struct row *row = &layers[osk->layer][r];
  int i = 0;
  for (; i < row->count - 1; i++) {
    double x0, w0, x1, w1;
    osk_slot(&g, row->kind, i, &x0, &w0);
    osk_slot(&g, row->kind, i + 1, &x1, &w1);
    if (lx < (x0 + w0 + x1) / 2)
      break;
  }
  press(server, finger, r, i);
  osk_draw(server);
  return true;
}

void osk_move(struct server *server, int finger, double x, double y) {
  struct osk *osk = &server->osk;
  if (!osk->dragging || osk->drag_finger != finger)
    return;
  const double u = u_of(server->panel);
  osk->x += (x - osk->drag_last_x) / u;
  osk->y += (y - osk->drag_last_y) / u;
  osk->drag_last_x = x;
  osk->drag_last_y = y;
  osk_draw(server);
}

void osk_lift(struct server *server, int finger) {
  if (finger < 0 || finger >= MAX_FINGERS)
    return;
  struct osk *osk = &server->osk;
  if (osk->dragging && osk->drag_finger == finger) {
    osk->dragging = false;
    osk_draw(server);
    return;
  }
  lift(server, finger);
  osk_draw(server);
}

void osk_cancel(struct server *server, int finger) {
  if (finger < 0 || finger >= MAX_FINGERS)
    return;
  struct osk *osk = &server->osk;
  if (osk->dragging && osk->drag_finger == finger) {
    osk->dragging = false;
    return;
  }
  const struct osk_key *key = osk->fingers[finger].key;
  if (key && key->does == HIDE)
    osk->fingers[finger].key = NULL;
  osk_lift(server, finger);
}

bool osk_at(const struct server *server, double x, double y) {
  const struct osk *osk = &server->osk;
  if (!server->shown || !osk->shown || !server->panel->keyboard)
    return false;
  const double u = u_of(server->panel);
  return x >= osk->x * u && x <= (osk->x + OSK_FLOAT_W) * u &&
         y >= osk->y * u && y <= (osk->y + OSK_TOTAL_H) * u;
}

void osk_release(struct server *server) {
  struct osk *osk = &server->osk;
  for (int i = 0; i < MAX_FINGERS; i++) {
    const struct osk_key *key = osk->fingers[i].key;
    if (key && key->does == TYPE && modifier(key) < 0) {
      keyboard_key(server, key->code, false);
      if (osk->fingers[i].shift)
        keyboard_key(server, KEY_LEFTSHIFT, false);
    }
    osk->fingers[i].key = NULL;
    osk->fingers[i].shift = false;
  }
  for (int m = 0; m < MODS; m++)
    while (osk->mods[m] != OFF)
      cycle(server, m);
  osk->holder = 0;
  osk->layer = LETTERS;
  osk->dragging = false;
}

void osk_show(struct server *server, bool on) {
  if (server->osk.shown == on)
    return;
  osk_release(server);
  server->osk.shown = on;
  shell_resized(server);
  server_damage_all(server);
  osk_draw(server);
  menu_draw(server); /* the handle stays above it */
}
