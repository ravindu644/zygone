/* Copyright (C) 2026 ravindu644 <droidcasts@protonmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later */
/* What is on the menu and where: the one list that menu.c draws and touches,
 * and that the tests tap. A new setting is a line in the table, and its value
 * in menu.c. */
#include "menu.h"

#include "../include/control.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

enum control { STEPS, SWITCH, CHOICES, DIRECTIONS, BUTTON, ABOUT };

static const struct {
  const char *name;
  int tab;
  enum control control;
  bool aside;       /* a change is seen on the desktop */
  bool phone_only;  /* a monitor has it on itself, or not at all */
  const char *unit; /* STEPS */
  const char *choices[2];
} settings[MENU_SETTINGS] = {
    [SET_MOVE] = {.name = "Shown on", .tab = TAB_SCREEN, .control = BUTTON},
    [SET_ZOOM] = {.name = "Zoom",
                  .tab = TAB_SCREEN,
                  .control = STEPS,
                  .aside = true,
                  .unit = "%"},
    [SET_BRIGHTNESS] = {.name = "Brightness",
                        .tab = TAB_SCREEN,
                        .control = STEPS,
                        .aside = true,
                        .phone_only = true,
                        .unit = "%"},
    [SET_REFRESH] = {.name = "Refresh rate",
                     .tab = TAB_SCREEN,
                     .control = STEPS,
                     .phone_only = true,
                     .unit = " Hz"},
    [SET_CAMERA] = {.name = "Use the camera area",
                    .tab = TAB_SCREEN,
                    .control = SWITCH,
                    .aside = true,
                    .phone_only = true},
    [SET_TURN] = {.name = "Rotate",
                  .tab = TAB_ROTATION,
                  .control = STEPS,
                  .aside = true,
                  .unit = "\xb0"},
    [SET_AUTO] = {.name = "Auto-rotate",
                  .tab = TAB_ROTATION,
                  .control = SWITCH,
                  .aside = true,
                  .phone_only = true},
    [SET_DIRECTIONS] = {.name = "Allowed directions",
                        .tab = TAB_ROTATION,
                        .control = DIRECTIONS,
                        .phone_only = true},
    [SET_KEYBOARD] = {.name = "Keyboard",
                      .tab = TAB_INPUT,
                      .control = CHOICES,
                      .choices = {"Off", "Docked"}},
    [SET_TOUCH] = {.name = "Touch",
                   .tab = TAB_INPUT,
                   .control = CHOICES,
                   .phone_only = true,
                   .choices = {"Touchscreen", "Touchpad"}},
    [SET_SPEED] = {.name = "Mouse speed",
                   .tab = TAB_INPUT,
                   .control = STEPS,
                   .unit = "%"},
    [SET_LEAVE] = {.name = "Leave the desktop",
                   .tab = TAB_ANDROID,
                   .control = BUTTON},
    [SET_ABOUT] = {.name = "About", .tab = TAB_MORE, .control = ABOUT},
};

static const char *const tabs[MENU_TABS] = {"Screen", "Rotation", "Input",
                                            "Android", "More"};

bool menu_steps_aside(int setting) { return settings[setting].aside; }

bool menu_has(const struct menu_view *view, int setting) {
  if (setting == SET_NONE || (view->on && settings[setting].phone_only))
    return false;
  return setting == SET_MOVE      ? view->plugged || view->on
         : setting == SET_REFRESH ? view->rate_count > 1
         : setting == SET_CAMERA  ? view->has_camera
                                  : true;
}

int menu_steps(const struct menu_view *view, int setting,
               int steps[STEPS_MOST]) {
  static const int speeds[] = {25,  50,  75,  100, 125,
                               150, 200, 300, 500, MOUSE_MOST};
  int count = 0;
  if (setting == SET_ZOOM)
    for (int zoom = ZOOM_LEAST; zoom <= ZOOM_MOST; zoom += 25)
      steps[count++] = zoom;
  else if (setting == SET_BRIGHTNESS)
    for (int p = MENU_BRIGHTNESS_LEAST; p <= 100; p += 10)
      steps[count++] = p;
  else if (setting == SET_TURN)
    for (int turn = 0; turn < 360; turn += 90)
      steps[count++] = turn;
  else if (setting == SET_REFRESH)
    for (; count < view->rate_count && count < STEPS_MOST; count++)
      steps[count] = view->rates[count];
  else if (setting == SET_SPEED)
    for (; count < (int)(sizeof(speeds) / sizeof(speeds[0])); count++)
      steps[count] = speeds[count];
  return count;
}

int menu_next(const struct menu_view *view, int setting, bool up) {
  const int now = view->values[setting];
  if (setting == SET_TURN) { /* round and round, past those left out */
    const int barred = view->on ? 0 : view->values[SET_DIRECTIONS];
    int turn = now;
    do
      turn = (turn + (up ? 90 : 270)) % 360;
    while (turn != now && barred >> turn / 90 & 1);
    return turn;
  }
  int steps[STEPS_MOST], next = now;
  const int count = menu_steps(view, setting, steps);
  for (int i = 0; i < count; i++)
    if (up ? steps[i] > now && next == now : steps[i] < now)
      next = steps[i];
  return next;
}

/* Where things go, in u. */
struct page {
  const struct menu_view *view;
  struct menu_item *items;
  int count;
};

static struct menu_item *add(struct page *p, int kind, int setting, int value,
                             double x, double y, double w, double h,
                             const char *text) {
  /* The most there can be fits: 16 rates, and all else there is at once. */
  struct menu_item *item = &p->items[p->count];
  if (p->count < MENU_ITEMS - 1)
    p->count++;
  memset(item, 0, sizeof(*item));
  item->kind = kind;
  item->setting = setting;
  item->value = value;
  item->x = (float)x;
  item->y = (float)y;
  item->w = (float)w;
  item->h = (float)h;
  item->pressed = p->view->pressed.kind == kind &&
                  p->view->pressed.setting == setting &&
                  p->view->pressed.value == value;
  if (text)
    snprintf(item->text, sizeof(item->text), "%s", text);
  return item;
}

/* What a finger works, the same both ways up: w wide, and 44 tall but for the
 * directions' 76. */
static void controls(struct page *p, int setting, double x, double y,
                     double w) {
  const struct menu_view *v = p->view;
  const int now = v->values[setting];
  switch (settings[setting].control) {
  case STEPS: {
    int steps[STEPS_MOST];
    const int count = menu_steps(v, setting, steps);
    const double each = (w - 112 + 4) / (count ? count : 1);
    const bool unknown = now <= 0 && setting != SET_TURN;
    add(p, ITEM_LESS, setting, 0, x, y, 44, 44, NULL)->off =
        unknown || menu_next(v, setting, false) == now;
    for (int i = 0; i < count; i++) {
      struct menu_item *step = add(p, ITEM_STEP, setting, steps[i],
                                   x + 54 + i * each, y, each, 44, NULL);
      step->lit = setting == SET_TURN ? steps[i] == now : steps[i] <= now;
      step->off = unknown;
    }
    add(p, ITEM_MORE, setting, 0, x + w - 44, y, 44, 44, NULL)->off =
        unknown || menu_next(v, setting, true) == now;
    break;
  }
  case CHOICES:
    add(p, ITEM_PILL, setting, 0, x, y, w, 44, NULL);
    for (int i = 0; i < 2; i++)
      add(p, ITEM_CHOICE, setting, i, x + i * w / 2, y, w / 2, 44,
          settings[setting].choices[i])
          ->lit = i == now;
    break;
  case DIRECTIONS:
    for (int i = 0; i < 4; i++) {
      const double wide = (w - 24) / 4;
      char name[8];
      snprintf(name, sizeof(name), "%d\xb0", i * 90);
      add(p, ITEM_DIRECTION, setting, i, x + i * (wide + 8), y, wide, 76, name)
          ->lit = !(now >> i & 1);
    }
    break;
  case BUTTON:
    add(p, ITEM_BUTTON, setting, v->on, x, y, w, 44,
        setting == SET_LEAVE ? "Back to Android"
        : v->on              ? "Move to phone"
                             : "Move to monitor");
    break;
  case SWITCH: /* its row is one */
  case ABOUT:
    break;
  }
}

static void value_text(const struct menu_view *v, int setting, char text[16]) {
  if (v->values[setting] <= 0 && setting != SET_TURN)
    snprintf(text, 16, "-"); /* not known */
  else
    snprintf(text, 16, "%d%s", v->values[setting], settings[setting].unit);
}

/* A row standing up: the name over its control. */
static double tall(int setting) {
  const enum control control = settings[setting].control;
  return control == SWITCH || setting == SET_MOVE ? 60
         : control == DIRECTIONS                  ? 130
         : control == ABOUT                       ? 132
         : setting == SET_LEAVE                   ? 112
                                                  : 104;
}
static void standing(struct page *p, int setting, double x, double y,
                     double w) {
  const struct menu_view *v = p->view;
  const enum control control = settings[setting].control;
  const char *const name = settings[setting].name;
  if (control == SWITCH) {
    add(p, ITEM_SWITCH, setting, 0, x, y, w, 56, name)->lit =
        v->values[setting];
  } else if (setting == SET_MOVE) {
    controls(p, setting, x, y + 6, w);
  } else if (setting == SET_LEAVE) {
    add(p, ITEM_TEXT, setting, 0, x, y + 12, w, 18,
        v->takeover ? "This ends the takeover." : "The desktop stays open.");
    add(p, ITEM_TEXT, setting, 1, x, y + 30, w, 18,
        v->takeover ? "Android starts again and asks for your PIN."
                    : "The Zygone app brings it back.");
    controls(p, setting, x, y + 60, w);
  } else {
    add(p, ITEM_NAME, setting, 0, x, y, w, 44, name);
    if (control == STEPS) {
      char text[16];
      value_text(v, setting, text);
      add(p, ITEM_VALUE, setting, 20, x + w - 90, y, 90, 44, text);
    }
    if (control == ABOUT)
      add(p, ITEM_ABOUT, setting, 0, x, y + 48, w, 76, NULL);
    controls(p, setting, x, y + (control == DIRECTIONS ? 44 : 48), w);
  }
}

/* And lying down: its name from x, its control from cx to the right edge. */
static double low(int setting) {
  const enum control control = settings[setting].control;
  return control == DIRECTIONS || control == ABOUT ? 84
         : setting == SET_LEAVE                    ? 88
                                                   : 56;
}
static void lying(struct page *p, int setting, double x, double y, double cx,
                  double right) {
  const struct menu_view *v = p->view;
  const enum control control = settings[setting].control;
  const char *const name = settings[setting].name;
  if (setting == SET_LEAVE) {
    add(p, ITEM_TEXT, setting, 0, x, y + 12, right - x, 18,
        v->takeover
            ? "This ends the takeover. Android starts again and asks for your "
              "PIN."
            : "The desktop stays open. The Zygone app brings it back.");
    y += 32;
  }
  const double h = setting == SET_LEAVE ? 56 : low(setting),
               middle = y + (h - 44) / 2;
  if (control == SWITCH) {
    add(p, ITEM_SWITCH, setting, 0, x, y, right - x, 56, name)->lit =
        v->values[setting];
    return;
  }
  add(p, ITEM_NAME, setting, 0, x, middle, cx - x - 12, 44, name);
  if (control == STEPS) {
    char text[16];
    value_text(v, setting, text);
    add(p, ITEM_VALUE, setting, 16, cx - 92, middle, 80, 44, text);
  } else if (setting == SET_MOVE) {
    add(p, ITEM_VALUE, setting, 0, cx - 92, middle, 80, 44,
        v->on ? "Monitor" : "Phone");
  } else if (control == ABOUT) {
    add(p, ITEM_ABOUT, setting, 0, cx, y + 4, right - cx, 76, NULL);
  }
  controls(p, setting, cx, control == DIRECTIONS ? y + 4 : middle, right - cx);
}

int menu_page(const struct menu_view *v, struct menu_item items[MENU_ITEMS]) {
  struct page p = {v, items, 0};
  const double u = menu_u(v->width, v->height), camera = v->camera / u;
  /* What the camera leaves, and of a glass that is wider than a phone's, the
   * middle. */
  double left = v->turn == 90 ? camera : 0, top = v->turn == 0 ? camera : 0,
         right = v->width / u - (v->turn == 270 ? camera : 0),
         bottom = v->height / u - (v->turn == 180 ? camera : 0);
  const bool lies = v->width > v->height;
  const double spare = (right - left - (lies ? 780 : 360)) / 2;
  if (spare > 0) {
    left += spare;
    right -= spare;
  }
  const double note_w = strlen(v->note) * 7 + 44;
  /* The tabs: along the bottom standing up, by the thumb lying down. */
  const double rail_h = fmin(68, (bottom - top - 24) / MENU_TABS) * MENU_TABS,
               rail_y = fmin(fmax(v->handle / u - rail_h / 2, top + MENU_EDGE),
                             bottom - MENU_EDGE - rail_h);
  const double nav_x = lies ? right - 88 : left + 8,
               nav_y = lies ? rail_y : bottom - 76,
               nav_w = lies ? 80 : right - left - 16,
               nav_h = lies ? rail_h : 64;
  const double x = left + 20, end = lies ? nav_x - 20 : right - 20,
               title_y = lies ? rail_y : top + 16, cx = x + 260;
  if (v->open) {
    if (!v->alone)
      add(&p, ITEM_TITLE, 0, 0, x, title_y, 240, 44, tabs[v->tab]);
    add(&p, ITEM_CLOSE, 0, 0, end - 44, title_y, 44, 44, NULL);
    double y = title_y + 56;
    for (int s = SET_NONE + 1; s < MENU_SETTINGS; s++) {
      if (settings[s].tab != v->tab || !menu_has(v, s))
        continue;
      const double h = lies ? low(s) : tall(s);
      if (!v->alone)
        add(&p, ITEM_ROW, s, 0, x, lies ? y : y - 2, end - x, h, NULL);
      else if (v->alone == s) /* where it was, so the finger stays */
        add(&p, ITEM_BAR, s, 0, x - 12, lies ? y - 3 : y - 6, end - x + 24,
            lies ? h + 6 : h + 4, NULL);
      if (v->alone && v->alone != s) {
      } else if (lies) {
        lying(&p, s, x, y, cx, end);
      } else {
        standing(&p, s, x, y, end - x);
      }
      y += h;
    }
    add(&p, ITEM_NAV, 0, 0, nav_x, nav_y, nav_w, nav_h, NULL);
    for (int i = 0; i < MENU_TABS; i++) {
      const double each = (lies ? nav_h : nav_w) / MENU_TABS;
      (lies ? add(&p, ITEM_TAB, 0, i, nav_x + 6, nav_y + i * each + 4,
                  nav_w - 12, each - 8, tabs[i])
            : add(&p, ITEM_TAB, 0, i, nav_x + i * each + 4, nav_y + 4, each - 8,
                  nav_h - 8, tabs[i]))
          ->lit = i == v->tab;
    }
  }
  if (*v->note && lies)
    add(&p, ITEM_NOTE, 0, 0, end - 56 - note_w, title_y, note_w, 44, v->note);
  else if (*v->note)
    add(&p, ITEM_NOTE, 0, 0, (left + right - note_w) / 2, nav_y - 56, note_w,
        44, v->note);
  return p.count;
}

const struct menu_item *menu_item_at(const struct menu_item *items, int count,
                                     double x, double y) {
  for (const struct menu_item *i = items + count; i-- > items;)
    if (x >= i->x && x < i->x + i->w && y >= i->y && y < i->y + i->h &&
        i->kind != ITEM_TITLE && i->kind != ITEM_TEXT && i->kind != ITEM_NOTE &&
        i->kind != ITEM_VALUE && i->kind != ITEM_PILL &&
        (i->kind != ITEM_NAME || settings[i->setting].aside))
      return i;
  return NULL;
}

const struct menu_item *menu_find(const struct menu_item *items, int count,
                                  int kind, int setting, int value) {
  for (const struct menu_item *i = items; i < items + count; i++)
    if (i->kind == kind && i->setting == setting && i->value == value)
      return i;
  return NULL;
}
