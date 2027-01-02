/* Copyright (C) 2026 ravindu644 <droidcasts@protonmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later */
/* Zygone's menu is drawn again only where it changed, and copied into pictures
 * that take turns, and the keyboard is drawn from kept pictures. After each of
 * many random touches, what they show has to be what a draw with nothing kept
 * gives, or something they were drawn from changed and nobody noticed. Before
 * that, where the menu's things are on glasses of every shape. */
#include "../src/include/control.h"
#include "../src/server/internal.h"
#include "../src/server/menu.h"
#include "../src/server/osk.h"
#include "../src/server/ring.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct server server;
static struct canvas page, keys; /* what the panel shows */

static void given(struct canvas *to, const uint32_t *pixels, int width,
                  int height) {
  free(to->pixels);
  *to = (struct canvas){0};
  if (!pixels)
    return;
  const size_t size = (size_t)width * (size_t)height * 4;
  *to = (struct canvas){malloc(size), width, height};
  memcpy(to->pixels, pixels, size);
}

/* As layer.c: the menu's pictures, of which Android holds some for a while, and
 * sometimes all. */
static struct ring ring;
static struct canvas made[RING_SIZE];
static uint32_t has[RING_SIZE], latest;
static int held[RING_SIZE], holds; /* oldest first */
static struct canvas extra;        /* while it holds them all */
static int lent = -1;
#define PADDING 8 /* of a row, as some phones have it */
static bool no_memory;
static bool menu_canvas(struct panel *panel, int width, int height, bool spare,
                        struct canvas *canvas, uint32_t *number) {
  (void)panel;
  if (no_memory)
    return false;
  if (made[0].width != width + PADDING || made[0].height != height || !latest) {
    for (int i = 0; i < RING_SIZE; i++) {
      canvas_size(&made[i], width + PADDING, height);
      memset(made[i].pixels, 0x55,
             (size_t)made[i].width * (size_t)made[i].height * 4);
      has[i] = 0;
    }
    ring_init(&ring, (struct rect){0});
    holds = 0;
  }
  while (holds && rand() % 3 == 0) {
    ring_back(&ring, held[0]);
    memmove(held, held + 1, (size_t)--holds * sizeof(held[0]));
  }
  lent = ring_take(&ring, &(struct rect){0});
  if (lent < 0 && spare)
    return false;
  if (lent < 0)
    canvas_size(&extra, width + PADDING, height);
  *canvas = lent < 0 ? extra : made[lent];
  *number = lent < 0 ? 0 : has[lent];
  return true;
}
static void menu(struct panel *panel, const struct sheet *sheet) {
  (void)panel;
  if (!sheet) {
    given(&page, NULL, 0, 0);
    latest = 0;
    return;
  }
  if (!sheet->number)
    return;
  latest = sheet->number;
  if (lent >= 0)
    has[lent] = sheet->number;
  if (sheet->spare) {
    ring_back(&ring, lent);
    return;
  }
  const struct canvas *from = lent < 0 ? &extra : &made[lent];
  if (lent >= 0)
    held[holds++] = lent;
  canvas_size(&page, sheet->width, sheet->height);
  for (int y = 0; y < sheet->height; y++)
    memcpy(page.pixels + y * page.width, from->pixels + y * from->width,
           (size_t)page.width * 4);
}

static void keyboard(struct panel *panel, const uint32_t *pixels, int width,
                     int height, int x, int y, double density) {
  (void)panel, (void)x, (void)y, (void)density;
  given(&keys, pixels, width, height);
}
static void button(struct panel *panel, const uint32_t *pixels, int width,
                   int height, int x, int y, double density) {
  (void)panel, (void)pixels, (void)width, (void)height, (void)x, (void)y;
  (void)density;
}

/* The rest of the server, as far as these two ask it. */
static struct {
  wl_event_loop_idle_func_t call;
  void *data;
} idles[8];
static int waiting;
static struct timer {
  wl_event_loop_timer_func_t call;
  void *data;
  bool on;
} timers[16];
static int timer_count;
struct wl_event_source *wl_event_loop_add_idle(struct wl_event_loop *loop,
                                               wl_event_loop_idle_func_t call,
                                               void *data) {
  (void)loop;
  idles[waiting].call = call;
  idles[waiting++].data = data;
  return (struct wl_event_source *)idles;
}
struct wl_event_source *wl_event_loop_add_timer(struct wl_event_loop *loop,
                                                wl_event_loop_timer_func_t call,
                                                void *data) {
  (void)loop;
  timers[timer_count].call = call;
  timers[timer_count].data = data;
  return (struct wl_event_source *)&timers[timer_count++];
}
int wl_event_source_remove(struct wl_event_source *source) {
  (void)source;
  return 0;
}
int wl_event_source_timer_update(struct wl_event_source *source, int ms) {
  ((struct timer *)source)->on = ms > 0;
  return 0;
}
static void run_timers(void) {
  for (int i = 0; i < timer_count; i++)
    if (timers[i].on && rand() % 4 == 0) {
      timers[i].on = false;
      timers[i].call(timers[i].data);
    }
}
void keyboard_key(struct server *s, uint32_t code, bool down) {
  (void)s, (void)code, (void)down;
}
void keyboard_caps(struct server *s, bool on) { (void)s, (void)on; }
void server_damage_all(struct server *s) { (void)s; }
void shell_resized(struct server *s) { (void)s; }
void pointer_covered(struct server *s) { (void)s; }
void pointer_resized(struct server *s) { (void)s; }
void server_log(const char *format, ...) {
  va_list args;
  va_start(args, format);
  vprintf(format, args);
  va_end(args);
  puts("");
}
/* server.c's */
struct rect rect_union(struct rect a, struct rect b) {
  if (rect_empty(a))
    return b;
  if (rect_empty(b))
    return a;
  return (struct rect){a.x1 < b.x1 ? a.x1 : b.x1, a.y1 < b.y1 ? a.y1 : b.y1,
                       a.x2 > b.x2 ? a.x2 : b.x2, a.y2 > b.y2 ? a.y2 : b.y2};
}
static void view(struct panel *panel, int turn, int zoom) { /* output.c's */
  const bool side = turn % 180 != 0;
  panel->turn = turn;
  panel->zoom = zoom;
  panel->width = (side ? panel->glass.height : panel->glass.width) * 100 / zoom;
  panel->height =
      (side ? panel->glass.width : panel->glass.height) * 100 / zoom;
}
static void setting(void *data, int kind, int value) {
  (void)data;
  struct panel *panel = server.panel;
  if (kind == CONTROL_BRIGHTNESS) {
    server_brightness(&server, value);
  } else if (kind == CONTROL_CUTOUT) {
    const int top = value ? 0 : panel->camera;
    panel->glass.height += panel->top - top;
    panel->top = top;
    view(panel, panel->turn, panel->zoom);
  } else if (kind == CONTROL_TURNS) {
    server_turns(&server, value);
  } else if (kind == CONTROL_AUTO) {
    server_auto(&server, value);
  } else if (kind == CONTROL_TURN) {
    view(panel, value, panel->zoom);
  } else if (kind == CONTROL_ZOOM) {
    view(panel, panel->turn, value);
  } else if (kind == CONTROL_REFRESH) {
    panel->hz = value;
  } else if (kind == CONTROL_MOUSE) {
    server.pointer.speed = value / 100.0;
  } else if (kind == CONTROL_TOUCHPAD) {
    server.pad.on = value;
  }
  osk_draw(&server);
  menu_draw(&server);
}

static void forget(struct canvas *c) {
  free(c->pixels);
  *c = (struct canvas){0};
}

/* Rows drawn alone round a pixel's edge the other way: 1 of 255 is the same. */
static bool same(const struct canvas *a, const struct canvas *b) {
  if (a->width != b->width || a->height != b->height)
    return false;
  const uint8_t *p = (const uint8_t *)a->pixels,
                *q = (const uint8_t *)b->pixels;
  for (size_t i = 0; i < (size_t)a->width * (size_t)a->height * 4; i++)
    if (abs(p[i] - q[i]) > 1) {
      printf("%dx%d: at %d, %d it is %d, not %d\n", a->width, a->height,
             (int)(i / 4) % a->width, (int)(i / 4) / a->width, p[i], q[i]);
      return false;
    }
  return true;
}

static bool fresh(int width, int height, int step, const char *what) {
  const struct canvas had_page = page, had_keys = keys;
  page = keys = (struct canvas){0};
  osk_forget(&server);
  server.menu.width = 0;
  latest = 0;
  menu_draw(&server);
  osk_draw(&server);
  const bool ok = same(&had_page, &page) && same(&had_keys, &keys);
  if (!ok)
    printf("%dx%d, step %d, %s: not what a new draw gives\n", width, height,
           step, what);
  free(had_page.pixels);
  free(had_keys.pixels);
  return ok;
}

static void run_idles(void) {
  while (waiting) {
    waiting--;
    idles[waiting].call(idles[waiting].data);
  }
}

static struct panel panel_of(int width, int height, int camera) {
  return (struct panel){.width = width,
                        .height = height,
                        .glass = {width, height, 70, 150},
                        .hz = 60,
                        .zoom = 100,
                        .density = 100,
                        .camera = camera,
                        .top = camera,
                        .menu_canvas = menu_canvas,
                        .menu = menu,
                        .keyboard = keyboard,
                        .button = button};
}
static void done(void) {
  osk_show(&server, false);
  menu_destroy(&server);
  timer_count = 0;
  latest = 0;
  forget(&page);
  forget(&keys);
}

static bool touches(int width, int height, int steps) {
  struct panel panel = panel_of(width, height, 80);
  server = (struct server){.panel = &panel, .shown = true};
  server.menu.brightness = 50;
  server_rates(&server, (const int[]){60, 90, 120}, 3);
  server.pointer.speed = 1;
  server.events.setting = setting;
  bool down[3] = {false}, on_menu = false, ok = true;
  double x = 0, y = 0;
  osk_show(&server, true);
  for (int step = 0; ok && step < steps; step++) {
    const int finger = rand() % 3, dice = rand() % 10;
    const char *what = "a key";
    const struct menu_state *m = &server.menu;
    if (on_menu) {
      what = dice < 2 ? "a slide on the menu" : "a lift from the menu";
      on_menu = dice < 2;
      menu_finger(&server, on_menu, x, y + (on_menu ? 9 : 0));
    } else if (m->open && dice < 8) {
      what = "a press on the menu"; /* most on a thing that does something */
      const struct menu_item *item = &m->items[rand() % m->count];
      const double u = menu_u(panel.width, panel.height);
      x = dice ? (item->x + item->w / 2) * u : rand() % panel.width;
      y = dice ? (item->y + item->h / 2) * u : rand() % panel.height;
      on_menu = menu_wants(&server, x, y);
    } else if (dice == 9) {
      what = "the keyboard comes or goes";
      osk_show(&server, !server.osk.shown);
      memset(down, 0, sizeof(down));
    } else if (dice == 7) {
      what = "a setting";
      if (rand() % 3 == 0)
        server_monitor(&server, rand() % 2, rand() % 4 == 0);
      if (rand() % 3 == 0)
        server_takeover(&server, rand() % 2);
      if (rand() % 2)
        setting(NULL, CONTROL_BRIGHTNESS, rand() % 2 * 40);
      else
        setting(NULL, CONTROL_CUTOUT, rand() % 2);
    } else if (dice == 8 || !server.osk.shown) {
      what = "a press on the handle";
      menu_button_at(panel.width, panel.height, osk_height(&server), MENU_RIGHT,
                     MENU_PLACE, &x, &y);
      on_menu = menu_wants(&server, x, y);
    } else if (down[finger]) {
      osk_lift(&server, finger);
      down[finger] = false;
    } else {
      down[finger] = osk_wants(&server, finger, rand() % panel.width,
                               panel.height - 1 - rand() % osk_height(&server));
    }
    run_idles();
    run_timers();
    /* Not each time, or nothing would ever be kept for long. */
    if (rand() % 3 == 0)
      ok = fresh(width, height, step, what);
  }
  done();
  return ok;
}

/* A tap on that thing of the menu's, on its tab. */
static void tap(int tab, int kind, int set, int value) {
  const double u = menu_u(server.panel->width, server.panel->height);
  server.menu.open = true;
  server.menu.tab = tab;
  server.menu.alone = SET_NONE;
  menu_draw(&server);
  const struct menu_item *item =
      menu_find(server.menu.items, server.menu.count, kind, set, value);
  if (!item)
    return;
  const double x = (item->x + item->w / 2) * u, y = (item->y + item->h / 2) * u;
  menu_wants(&server, x, y);
  menu_finger(&server, false, x, y);
  run_idles();
}
static bool turned(const char *what, int turn, int barred) {
  if (server.panel->turn == turn && server.menu.barred == barred)
    return true;
  printf("%s: at %d with %d left out, not %d with %d\n", what,
         server.panel->turn, server.menu.barred, turn, barred);
  return false;
}

/* The arrows pass the orientations that are off, and the last one stays on. */
static bool orientations(void) {
  struct panel panel = panel_of(720, 1600, 0);
  view(&panel, 90, 100);
  server = (struct server){.panel = &panel, .shown = true};
  server.events.setting = setting;
#define SWITCH(i) tap(TAB_ROTATION, ITEM_DIRECTION, SET_DIRECTIONS, i)
#define RIGHT() tap(TAB_ROTATION, ITEM_MORE, SET_TURN, 0)
#define LEFT() tap(TAB_ROTATION, ITEM_LESS, SET_TURN, 0)
  SWITCH(0);
  SWITCH(2);
  bool ok = turned("0 and 180 off", 90, 5);
  RIGHT();
  ok = turned("right, past 180", 270, 5) && ok;
  RIGHT();
  ok = turned("right, past 0", 90, 5) && ok;
  LEFT();
  ok = turned("left, past 0", 270, 5) && ok;
  SWITCH(3); /* the one shown: it stays until the next turn */
  ok = turned("270 off", 270, 13) && ok;
  SWITCH(1);
  ok = turned("90 is the last one", 270, 13) && ok;
  LEFT();
  ok = turned("to the only one", 90, 13) && ok;
  LEFT();
  ok = turned("nowhere else to go", 90, 13) && ok;
  SWITCH(0);
  ok = turned("0 on again", 90, 12) && ok;
  tap(TAB_ROTATION, ITEM_STEP, SET_TURN, 180); /* asked for by name */
  ok = turned("to one that the arrows pass", 180, 12) && ok;
#undef SWITCH
#undef RIGHT
#undef LEFT
  done();
  return ok;
}

/* The keys go to the next step, whatever it is at, and stop at the ends. */
static bool steps(void) {
  static const struct {
    int set, rates, from, kind, to;
  } taps[] = {{SET_REFRESH, 3, 60, ITEM_MORE, 120},
              {SET_REFRESH, 3, 120, ITEM_MORE, 144},
              {SET_REFRESH, 3, 144, ITEM_MORE, 144},
              {SET_REFRESH, 3, 144, ITEM_LESS, 120},
              {SET_REFRESH, 3, 60, ITEM_LESS, 60},
              {SET_REFRESH, 3, 90, ITEM_MORE, 120},
              {SET_REFRESH, 3, 90, ITEM_LESS, 60},
              {SET_REFRESH, 1, 60, ITEM_MORE, 60}, /* no row */
              {SET_BRIGHTNESS, 0, 55, ITEM_MORE, 60},
              {SET_BRIGHTNESS, 0, 55, ITEM_LESS, 50},
              {SET_BRIGHTNESS, 0, 4, ITEM_LESS, 4}, /* never black */
              {SET_BRIGHTNESS, 0, 100, ITEM_MORE, 100},
              {SET_BRIGHTNESS, 0, 0, ITEM_MORE, 0}, /* not known */
              {SET_ZOOM, 0, 300, ITEM_MORE, 300},
              {SET_ZOOM, 0, 110, ITEM_MORE, 125},
              {SET_ZOOM, 0, 50, ITEM_LESS, 50},
              {SET_SPEED, 0, 130, ITEM_LESS, 125},
              {SET_SPEED, 0, 10, ITEM_LESS, 10},
              {SET_SPEED, 0, 500, ITEM_MORE, 1000}};
  struct panel panel = panel_of(720, 1600, 0);
  server = (struct server){.panel = &panel, .shown = true};
  server.events.setting = setting;
  bool ok = true;
  for (size_t i = 0; i < sizeof(taps) / sizeof(taps[0]); i++) {
    const int set = taps[i].set, from = taps[i].from;
    server.pointer.speed = set == SET_SPEED ? from / 100.0 : 1;
    server.menu.brightness = set == SET_BRIGHTNESS ? from : 50;
    view(&panel, 0, set == SET_ZOOM ? from : 100);
    panel.hz = set == SET_REFRESH ? from : 60;
    server_rates(&server, (const int[]){60, 120, 144}, taps[i].rates);
    server.menu.waits = 0; /* the one before was a second ago */
    tap(set == SET_SPEED ? TAB_INPUT : TAB_SCREEN, taps[i].kind, set, 0);
    const int now = set == SET_SPEED ? (int)lround(server.pointer.speed * 100)
                    : set == SET_BRIGHTNESS ? server.menu.brightness
                    : set == SET_ZOOM       ? panel.zoom
                                            : panel.hz;
    if (now != taps[i].to) {
      printf("setting %d at %d: to %d, not %d\n", set, from, now, taps[i].to);
      ok = false;
    }
  }
  done();
  return ok;
}

/* On every glass, each thing is on it whole, a finger on its middle gets it, no
 * two rows share a place, and the titles are on one line. */
static bool places(void) {
  static const int glasses[][3] = {
      {1080, 2340, 96}, {720, 1520, 59}, {1440, 3120, 130}, {1600, 2560, 0},
      {1840, 2208, 90}, {1080, 1920, 0}, {480, 854, 0},     {2560, 1600, 0},
      {2208, 1840, 90}, {1920, 1080, 0}, {3840, 2160, 0}};
  static const int rates[16] = {24, 30, 48,  50,  60,  72,  75,  80,
                                90, 96, 100, 120, 125, 144, 165, 240};
  for (size_t i = 0; i < sizeof(glasses) / sizeof(glasses[0]); i++)
    for (int all = 0; all < 2 * 2 * 4 * 2 * MENU_TABS; all++) {
      const int tab = all % MENU_TABS, turn = all / MENU_TABS % 4 * 90,
                w = glasses[i][turn % 180 != 0],
                h = glasses[i][turn % 180 == 0];
      const bool on = all / MENU_TABS / 4 % 2,
                 takeover = all / MENU_TABS / 8 % 2;
      double title = -1;
      for (int alone = 0; alone < MENU_SETTINGS; alone++) {
        struct menu_view v = {.width = w,
                              .height = h,
                              .camera =
                                  all / MENU_TABS / 16 ? glasses[i][2] : 0,
                              .turn = turn,
                              .handle = h * 0.9,
                              .open = true,
                              .tab = tab,
                              .alone = alone,
                              .plugged = true,
                              .on = on,
                              .has_camera = true,
                              .takeover = takeover,
                              .rates = rates,
                              .rate_count = 16,
                              .note = ""};
        struct menu_item items[MENU_ITEMS];
        const double u = menu_u(w, h);
        const int count = menu_page(&v, items);
        bool ok = count < MENU_ITEMS - 1;
        for (int a = 0; a < count; a++) {
          const struct menu_item *p = &items[a];
          const double x1 = turn == 90 ? v.camera / u : 0,
                       y1 = turn == 0 ? v.camera / u : 0,
                       x2 = (turn == 270 ? w - v.camera : w) / u,
                       y2 = (turn == 180 ? h - v.camera : h) / u;
          ok &= p->x >= x1 && p->y >= y1 && p->x + p->w <= x2 + 0.01 &&
                p->y + p->h <= y2 + 0.01;
          const struct menu_item *at =
              menu_item_at(items, count, p->x + p->w / 2, p->y + p->h / 2);
          if (p->kind >= ITEM_LESS && p->kind != ITEM_PILL)
            ok &= at == p;
          if (p->kind == ITEM_TITLE) {
            ok &= title < 0 || title == p->y;
            title = p->y;
          }
          for (int b = 0; b < a; b++)
            if (p->kind == ITEM_ROW || p->kind == ITEM_NAV)
              if (items[b].kind == ITEM_ROW)
                ok &= p->x >= items[b].x + items[b].w ||
                      p->y >= items[b].y + items[b].h - 0.01;
          if (!ok) {
            printf("%dx%d at %d, tab %d, alone %d, monitor %d: thing %d of "
                   "kind %d, setting %d at %.1f, %.1f, %.1f by %.1f\n",
                   w, h, turn, tab, alone, on, a, p->kind, p->setting, p->x,
                   p->y, p->w, p->h);
            return false;
          }
        }
      }
    }
  return true;
}

/* zygone answers later, and with a tap on + and one on - before that, what was
 * chosen last stays: on the page, and for the next tap. */
static int asked_last;
static void ask_only(void *data, int kind, int value) {
  (void)data;
  if (kind == CONTROL_ZOOM)
    asked_last = value;
}
static bool answers(void) {
  struct panel panel = panel_of(720, 1600, 0);
  server = (struct server){.panel = &panel, .shown = true};
  server.events.setting = ask_only;
  tap(TAB_SCREEN, ITEM_MORE, SET_ZOOM, 0);
  tap(TAB_SCREEN, ITEM_LESS, SET_ZOOM, 0);
  bool ok = asked_last == 100;
  view(&panel, 0, 125); /* the first one's */
  menu_draw(&server);
  const struct menu_item *value =
      menu_find(server.menu.items, server.menu.count, ITEM_VALUE, SET_ZOOM, 20);
  ok = ok && value && !strcmp(value->text, "100%");
  tap(TAB_SCREEN, ITEM_MORE, SET_ZOOM, 0);
  ok = ok && asked_last == 125;
  if (!ok)
    printf("a late answer: the page has %s, and %d was asked\n",
           value ? value->text : "nothing", asked_last);
  done();
  return ok;
}

/* No memory for the page: it does not take touches that nobody can see why. */
static bool unseen(void) {
  struct panel panel = panel_of(720, 1600, 0);
  server = (struct server){.panel = &panel, .shown = true, .menu.open = true};
  no_memory = true;
  menu_draw(&server);
  const bool takes = menu_at(&server, 360, 800);
  no_memory = false;
  if (takes)
    printf("a page that could not be drawn takes touches\n");
  done();
  return !takes;
}

int main(void) {
  srand(1);
  /* The second has rows that are no whole number of pixels. */
  return places() && orientations() && steps() && answers() && unseen() &&
                 touches(720, 1600, 500) && touches(720, 1520, 1500)
             ? 0
             : 1;
}
