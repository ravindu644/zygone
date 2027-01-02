/* Copyright (C) 2026 ravindu644 <droidcasts@protonmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later */
/* The server on a panel that is memory, and the checks of what it gives that
 * panel. Everything a phone does by itself happens when the input says so. */
#include "../../src/server/draw.h"
#include "../../src/server/ring.h"
#include "fuzz.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <stdarg.h>
#include <string.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

struct world world;

static int files_before, control_read = -1, touch_read = -1;
static bool refuses_stacks, copies, picky;

/* As layer.c has them: pictures that take turns. */
static struct ring ring;
static uint32_t *pictures[RING_SIZE];
static int drawn = -1, posted = -1;

/* What adopt() made. */
struct adopted {
  ino_t file;
  int width, height, shown;
};
static int adopted;

/* What the panel reads: the last show()'s first. */
struct reading {
  struct adopted *of[MAX_SHOWN];
  int count;
};
static struct reading reads[MAX_LEAVING + 4];
static int reads_count, released_write = -1;

/* Settings that came from the guest or the menu, on their way to zygone and
 * back. */
static int asked[16][2], asked_count;

void server_log(const char *format, ...) {
  char line[512];
  va_list args;
  va_start(args, format);
  vsnprintf(line, sizeof(line), format, args);
  va_end(args);
  if (getenv("FUZZ_LOG"))
    fprintf(stderr, "%s\n", line);
}

void fuzz_stop(struct wl_display *display) {
  (void)display;
  world.stopped = true;
}

static bool pictures_make(struct panel *panel) {
  const size_t size = (size_t)panel_pixels(panel->width, panel->density) *
                      (size_t)panel_pixels(panel->height, panel->density) * 4;
  for (int i = 0; i < RING_SIZE; i++) {
    free(pictures[i]);
    MUST((pictures[i] = malloc(size)));
  }
  ring_init(&ring, (struct rect){0, 0, panel->width, panel->height});
  drawn = posted = -1;
  return true;
}

static uint32_t *lock(struct panel *panel, struct rect *damage, int *stride) {
  /* Exynos' gralloc refuses it, and the visit is over. */
  MUST(damage->x1 >= 0 && damage->y1 >= 0 && damage->x2 <= panel->width &&
       damage->y2 <= panel->height);
  drawn = ring_take(&ring, damage);
  MUST(drawn >= 0);
  *stride = panel_pixels(panel->width, panel->density);
  return pictures[drawn];
}

static void post(struct panel *panel) {
  (void)panel;
  MUST(drawn >= 0);
  if (posted >= 0)
    ring_back(&ring, posted);
  posted = drawn;
  drawn = -1;
}

static bool dense(struct panel *panel, int density) {
  if (picky)
    return false; /* no memory */
  panel->density = density;
  return pictures_make(panel);
}

static void vsync(struct panel *panel) { (void)panel; }

static int any_fence(struct panel *panel) {
  (void)panel;
  return picky ? -1 : shim_fence();
}

static void *adopt(struct panel *panel, int fd, bool whole, int width,
                   int height, int stride) {
  (void)panel;
  struct stat st;
  MUST(fstat(fd, &st) == 0);
  MUST(width > 0 && height > 0);
  MUST(!whole ||
       (int64_t)(uint32_t)stride * (height - 1) + width * 4ll <= st.st_size);
  if (!whole || stride % 64 || (picky && height > 32))
    return NULL;
  struct adopted *a = calloc(1, sizeof(*a));
  *a = (struct adopted){.file = st.st_ino, .width = width, .height = height};
  adopted++;
  return a;
}

static void forget(struct panel *panel, void *picture) {
  (void)panel;
  struct adopted *a = picture;
  MUST(a->shown == 0 || !world.server); /* the panel still reads it */
  adopted--;
  free(a);
}

/* SurfaceFlinger ends whoever gives it a rectangle the wrong way round. */
static void valid(struct rect r) { MUST(r.x1 <= r.x2 && r.y1 <= r.y2); }

static bool show(struct panel *panel, struct shown *stack, int count,
                 int *read) {
  (void)panel;
  *read = -1;
  if (refuses_stacks && count > 1)
    return false;
  MUST(count <= MAX_SHOWN);
  MUST(reads_count <= MAX_LEAVING);
  memmove(&reads[1], &reads[0], sizeof(reads[0]) * (size_t)reads_count++);
  reads[0].count = 0;
  bool copied = false;
  for (int i = 0; i < count; i++) {
    struct adopted *a = stack[i].picture;
    const struct rect from = stack[i].from;
    valid(from);
    valid(stack[i].to);
    MUST(from.x1 >= 0 && from.y1 >= 0 && from.x2 <= a->width &&
         from.y2 <= a->height);
    if (stack[i].fence >= 0)
      MUST(close(stack[i].fence) == 0);
    stack[i].copied = copies && !stack[i].opaque;
    copied |= stack[i].copied;
    if (!stack[i].copied) {
      a->shown++;
      reads[0].of[reads[0].count++] = a;
    }
  }
  if (copied)
    *read = shim_fence();
  return true;
}

bool world_reads(ino_t file) {
  for (int i = 0; i < reads_count; i++)
    for (int j = 0; j < reads[i].count; j++)
      if (reads[i].of[j]->file == file)
        return true;
  return false;
}

/* For each show() but the first, what was there before it is given back. */
void world_release(void) {
  if (reads_count < 2)
    return;
  const struct reading *last = &reads[--reads_count];
  for (int i = 0; i < last->count; i++)
    last->of[i]->shown--;
  MUST(write(released_write, "", 1) == 1);
}

static void overlay(struct panel *panel, const uint32_t *pixels, int width,
                    int height, int x, int y, double density) {
  (void)panel;
  (void)x;
  (void)y;
  MUST(width >= 0 && height >= 0 && density > 0);
  if (pixels)
    MUST(!__asan_region_is_poisoned((void *)pixels,
                                    (size_t)width * (size_t)height * 4));
}

static struct canvas made;
static uint32_t made_has;
static bool menu_canvas(struct panel *panel, int width, int height, bool spare,
                        struct canvas *canvas, uint32_t *has) {
  (void)panel;
  (void)spare;
  if (made.width != width || made.height != height)
    made_has = 0;
  *has = made_has;
  MUST(width > 0 && height > 0 && canvas_size(&made, width, height));
  *canvas = made;
  return true;
}
static void menu(struct panel *panel, const struct sheet *sheet) {
  if (!sheet)
    return;
  MUST(sheet->width == made.width && sheet->height == made.height);
  if (sheet->number)
    made_has = sheet->number;
  overlay(panel, made.pixels, sheet->width, sheet->height, 0, 0, 1);
}

static void active(void *data, bool touch) {
  (void)data;
  (void)touch;
}

static void later(int what, int value) {
  if (asked_count == 16)
    return;
  asked[asked_count][0] = what;
  asked[asked_count++][1] = value;
}

static void picture(void *data) {
  (void)data;
  later(CONTROL_SHOW, 0);
}

static void gpu_user(void *data, int pid) {
  (void)data;
  MUST(pid == getpid());
  if (shim_kgsl && !picky)
    later(CONTROL_GPU, 0);
}

static void setting(void *data, int kind, int value) {
  (void)data;
  if (kind == CONTROL_BRIGHTNESS)
    server_brightness(world.server, value);
  else
    later(kind, value);
}

static void leave(void *data) {
  (void)data;
  later(CONTROL_HIDE, 0);
}

static void menu_opened(void *data, bool there) {
  (void)data;
  if (there)
    later(CONTROL_MONITOR, 1);
}

static void move(void *data) {
  (void)data;
  later(CONTROL_MONITOR, world.server->menu.on ? 1 : 3);
}

static void view(int turn, int zoom) {
  struct panel *panel = &world.panel;
  panel_view(panel, turn, zoom);
  if (panel->width < 1 || panel->height < 1)
    panel_view(panel, turn, 100);
  pictures_make(panel);
  server_resized(world.server);
}

/* android.c's control(), with the same tests. */
void world_ask(int what, int value) {
  struct panel *panel = &world.panel;
  struct server *server = world.server;
  switch (what) {
  case CONTROL_SHOW:
    if (world.touch < 0) {
      int ends[2];
      MUST(socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0,
                      ends) == 0);
      world.touch = ends[0];
      touch_read = ends[1];
      if (!server_add_touch(server, touch_read, value & 1 ? 99 : 1079,
                            value & 1 ? 199 : 2339, value & 2)) {
        close(touch_read); /* there was no memory */
        close(world.touch);
        world.touch = touch_read = -1;
      }
    }
    if (!server->menu.brightness)
      server_brightness(server, 60);
    server_show(server);
    break;
  case CONTROL_WAKE:
    server_show(server);
    break;
  case CONTROL_GPU:
    server_add_gpu(server, getpid(), eventfd(0, EFD_CLOEXEC));
    break;
  case CONTROL_SLEEP:
    server_sleep(server);
    break;
  case CONTROL_HIDE:
    server_hide(server);
    close(world.touch);
    world.touch = touch_read = -1;
    for (int i = 0; i < 4; i++) {
      close(world.devices[i]);
      world.devices[i] = -1;
    }
    break;
  case CONTROL_MOUSE:
    if (value >= MOUSE_LEAST && value <= MOUSE_MOST)
      server_mouse_speed(server, value);
    break;
  case CONTROL_TOUCHPAD:
    server_touchpad(server, value & 1);
    break;
  case CONTROL_TURN:
    if (value % 90 == 0 && value >= 0 && value < 360 && value != panel->turn)
      view(value, panel->zoom);
    break;
  case CONTROL_AUTO:
    server_auto(server, value & 1);
    break;
  case CONTROL_TURNS:
    server_turns(server, value);
    break;
  case CONTROL_REFRESH:
    if (value >= REFRESH_LEAST && value <= REFRESH_MOST) {
      server_rates(server, (const int[]){60, 90, 120}, value % 4);
      panel->hz = value;
      server_resized(server);
    }
    break;
  case CONTROL_ZOOM:
    if (value >= ZOOM_LEAST && value <= ZOOM_MOST && value != panel->zoom)
      view(panel->turn, value);
    break;
  case CONTROL_CUTOUT:
    if (panel->camera > 0 && (value & 1) != (panel->top == 0)) {
      panel_camera(panel, value & 1);
      view(panel->turn, panel->zoom);
    }
    break;
  case CONTROL_BUTTON:
    server_menu_place(server, value);
    break;
  case CONTROL_HINTED:
    server_hinted(server, value != 0);
    break;
  case CONTROL_BRIGHTNESS:
    server_brightness(server, value);
    break;
  case CONTROL_MONITOR:
    server_monitor(server, value & 1, value & 2);
    server_takeover(server, value & 4);
    break;
  case CONTROL_VOLUME:
    server_volume(server, value & 1);
    break;
  }
}

void world_device(int which, const uint8_t *shape) {
  struct server *server = world.server;
  if (world.devices[which] >= 0) {
    close(world.devices[which]);
    world.devices[which] = -1;
    return;
  }
  int ends[2];
  MUST(socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0,
                  ends) == 0);
  world.devices[which] = ends[0];
  /* As input.c lets them through: no axis without a length. */
  const int from = (int8_t)shape[0] * 16, width = 1 + shape[1] * 32,
            height = 1 + shape[2] * 32;
  if (which == DEVICE_PAD)
    server_add_pad(server, ends[1],
                   &(struct touchpad){.x = from,
                                      .y = -from,
                                      .width = width,
                                      .height = height,
                                      .width_mm = 1.0f + shape[3],
                                      .height_mm = 1.0f + shape[4],
                                      .clickpad = shape[5] & 1,
                                      .pressure = shape[5] & 2});
  else if (which == DEVICE_PEN)
    server_add_pen(server, ends[1], &(struct pen){from, -from, width, height});
  else
    server_add_device(server, ends[1], which == DEVICE_KEYS || shape[5] & 1,
                      which == DEVICE_MICE);
}

void world_events(int fd, const int (*events)[3], int count) {
  struct input_event all[32];
  MUST(count <= 32);
  memset(all, 0, sizeof(all));
  for (int i = 0; i < count; i++) {
    all[i].type = (uint16_t)events[i][0];
    all[i].code = (uint16_t)events[i][1];
    all[i].value = events[i][2];
  }
  if (fd >= 0 && write(fd, all, sizeof(all[0]) * (size_t)count) < 0)
    MUST(errno == EAGAIN || errno == EPIPE);
}

void world_turn(void) {
  if (world.stopped)
    return;
  wl_event_loop_dispatch(world.server->loop, 0);
  /* The answers come between two reads. */
  const int count = asked_count;
  int now[16][2];
  memcpy(now, asked, sizeof(now));
  asked_count = 0;
  for (int i = 0; i < count; i++)
    world_ask(now[i][0], now[i][1]);
  wl_display_flush_clients(world.server->display);
}

void world_vsync(void) { eventfd_write(world.panel.vsync_fd, 1); }

void world_begin(const uint8_t *shape) {
  static const int sizes[][2] = {{64, 128}, {72, 156}, {156, 72}, {90, 160},
                                 {40, 41},  {128, 64}, {33, 70},  {180, 390}};
  static const int zooms[] = {100, 150, 50, 200, 125, 300, 75, 101};
  const uint8_t can = shape[1];
  files_before = shim_open_files(false);
  touch_read = -1;
  shim_begin((uint32_t)shape[6] << 8 | shape[7]);
  shim_kgsl = can & 1;
  refuses_stacks = can & 2;
  copies = can & 4;
  picky = (can & 0x38) == 0x38;
  asked_count = reads_count = 0;
  world = (struct world){
      .touch = -1,
      .control = -1,
      .devices = {-1, -1, -1, -1},
      .panel = {.hz = shape[2] & 1 ? 60 : 90,
                .glass = {sizes[shape[0] % 8][0], sizes[shape[0] % 8][1],
                          10 + shape[4], 20 + shape[5]},
                .top = shape[2] & 2 ? 5 : 0,
                .camera = shape[2] & 6 ? 5 : 0,
                .gpu = can & 0x40 ? 0 : 0xe280,
                .lock = lock,
                .post = post,
                .vsync = vsync,
                .vsync_fd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK)}};
  struct panel *panel = &world.panel;
  if (!(shape[2] & 8))
    panel->dense = dense;
  if (shape[2] & 16) { /* they take most of the time: not always */
    panel->menu_canvas = menu_canvas;
    panel->menu = menu;
    panel->button = panel->keyboard = panel->pointer = overlay;
  }
  int released[2] = {-1, -1};
  if (!(can & 0x80) && panel->gpu) {
    MUST(pipe2(released, O_CLOEXEC | O_NONBLOCK) == 0);
    panel->released_fd = released[0];
    panel->adopt = adopt;
    panel->forget = forget;
    panel->show = show;
    panel->cursor = overlay;
    panel->any_fence = can & 8 ? any_fence : NULL;
    reads_count = 1; /* what was there before the first */
    reads[0].count = 0;
  }
  released_write = released[1];
  panel_view(panel, shape[3] % 4 * 90, zooms[shape[3] / 4 % 8]);
  pictures_make(panel);
  world.server = server_create(-1, panel,
                               &(struct server_events){.picture = picture,
                                                       .gpu_user = gpu_user,
                                                       .setting = setting,
                                                       .active = active,
                                                       .leave = leave,
                                                       .menu = menu_opened,
                                                       .move = move,
                                                       .empty_ms = 2000});
  MUST(world.server);
  int ends[2];
  MUST(pipe2(ends, O_CLOEXEC | O_NONBLOCK) == 0);
  world.control = ends[1];
  control_read = ends[0];
  server_settings(world.server, control_read);
  if (shape[2] & 32)
    server_touchpad(world.server, true);
}

static void nobody_left(const struct server *server) {
  MUST(wl_list_empty(&server->toplevels) && wl_list_empty(&server->popups));
  MUST(wl_list_empty(&server->callbacks) && wl_list_empty(&server->seats));
  MUST(wl_list_empty(&server->outputs) && wl_list_empty(&server->touches));
  MUST(wl_list_empty(&server->fractionals));
  MUST(wl_list_empty(&server->gpu_users));
  MUST(wl_list_empty(&server->data_devices) && !server->selection);
  MUST(wl_list_empty(&server->pointer.resources));
  MUST(!server->pointer.focus && !server->pointer.cursor);
  MUST(wl_list_empty(&server->keyboard.resources) && !server->keyboard.focus);
  for (int i = 0; i < GESTURES; i++)
    MUST(wl_list_empty(&server->gestures[i]));
}

/* Every client has hung up. What they had has to be gone, and what the panel
 * had of theirs goes when it gives that back. */
void world_end(void) {
  struct server *server = world.server;
  if (!world.stopped) {
    for (int i = 0; i < 4; i++)
      world_turn();
    nobody_left(server);
    do { /* frames that wait, one after the other */
      world_release();
      world_vsync();
      world_turn();
    } while (shim_signal_all() || (reads_count > 1 && !world.stopped));
    world_turn();
    MUST(world.stopped || !server->leaving_count);
    MUST(world.stopped || !server->reading.count);
  }
  world.server = NULL; /* whatever it still shows goes with it */
  server_destroy(server);
  MUST(adopted == 0);
  close(world.touch);
  close(touch_read); /* which seat_finish() leaves to the process's end */
  close(world.control);
  close(control_read);
  for (int i = 0; i < 4; i++)
    close(world.devices[i]);
  close(world.panel.vsync_fd);
  if (released_write >= 0) {
    close(released_write);
    close(world.panel.released_fd);
  }
  shim_end();
  MUST(shim_open_files(false) == files_before || shim_open_files(true) < 0);
}
