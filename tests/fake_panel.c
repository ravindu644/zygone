/* Copyright (C) 2026 ravindu644 <droidcasts@protonmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later */
/* The server on a panel that is a file, so stock clients can test it on any
 * Linux machine.
 *
 * usage: fake-panel SOCKET WIDTH HEIGHT HZ IMAGE [TOUCH_FIFO [DEVICE_FIFO]]
 *
 * IMAGE always holds the last frame, RGBA rows padded by PAD pixels as phones
 * do. TOUCH_FIFO takes struct input_event, with axes as large as the panel.
 * Prints "picture" when a client first has one, and "frames N" at the end.
 *
 * With TOUCHPAD set the touchscreen moves the mouse, as a laptop's does.
 *
 * PAD names a fifo that takes a real touchpad's events: a clickpad 70 mm wide
 * and high, like the panel's width, with two units for each of its pixels.
 *
 * PEN names a fifo that takes a pen's, with two units for each of the glass's
 * pixels.
 *
 * CONTROL names a fifo that is read as a guest's control pipe.
 *
 * VSYNC_MS makes its clock tick that many milliseconds apart, whatever HZ says,
 * and never if it is 0.
 *
 * With DIRECT set it also shows dma-bufs without a copy, like a phone that can.
 * It reads each one until 8 ms after the next is there, or RELEASE_MS, and
 * complains when somebody draws into it before that. It takes stacks of them,
 * as layers, up to LAYERS if that is set.
 *
 * With GLASS set IMAGE is what the glass shows, a zoomed picture stretched as
 * SurfaceFlinger does it, but to the nearest pixel. Else it is the panel as the
 * guest counts it. */
#include "../src/include/control.h"
#include "../src/server/draw.h"
#include "../src/server/ring.h"
#include "../src/server/server.h"

#include <fcntl.h>
#include <math.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <sys/mman.h>
#include <sys/signalfd.h>
#include <sys/socket.h>
#include <sys/sysmacros.h>
#include <sys/timerfd.h>
#include <sys/un.h>
#include <unistd.h>

#define PAD 16

static uint32_t *pixels; /* IMAGE: what the panel shows */
static size_t pixels_size;
void server_log(const char *format, ...) {
  va_list args;
  va_start(args, format);
  vfprintf(stderr, format, args);
  va_end(args);
  fputc('\n', stderr);
}

/* IMAGE's size, or the glass's as the guest sees it: turned. */
static int image_width(const struct panel *panel) {
  return panel_pixels(panel->width, getenv("GLASS") ? panel->zoom : 100);
}
static int image_height(const struct panel *panel) {
  return panel_pixels(panel->height, getenv("GLASS") ? panel->zoom : 100);
}

static unsigned long frames, menus; /* menus: pictures of the menu card */
static struct server *server;

/* Drawn into one of RING_SIZE pictures, as on a phone, and only what lock()
 * asks for. A picture is in use until the next one is posted. */
static struct ring ring;
static uint32_t *pictures[RING_SIZE];
static int drawn = -1, posted = -1;

static uint32_t *lock(struct panel *panel, struct rect *damage, int *stride) {
  /* Exynos' gralloc refuses to lock more than the picture: so do we. */
  if (damage->x1 < 0 || damage->y1 < 0 || damage->x2 > panel->width ||
      damage->y2 > panel->height) {
    fprintf(stderr, "lock outside the panel: %d,%d %d,%d\n", damage->x1,
            damage->y1, damage->x2, damage->y2);
    return NULL;
  }
  *stride = panel_pixels(panel->width, panel->density) + PAD;
  drawn = ring_take(&ring, damage);
  return drawn < 0 ? NULL : pictures[drawn];
}

static void view(struct panel *panel, int turn, int zoom) {
  /* A busy desktop has drawn something not shown yet when the panel turns:
   * all of it, at the size before. */
  server_resized(server);
  panel_view(panel, turn, zoom);
  pixels_size =
      (size_t)(image_width(panel) + PAD) * (size_t)image_height(panel) * 4;
  ring_init(&ring, (struct rect){0, 0, panel->width, panel->height});
  drawn = posted = -1;
  server_resized(server);
}

/* NO_DENSE: a phone without the memory for them. */
static bool dense(struct panel *panel, int density) {
  if (getenv("NO_DENSE"))
    return false;
  printf("pictures at %d%%\n", density);
  fflush(stdout);
  panel->density = density;
  ring_init(&ring, (struct rect){0, 0, panel->width, panel->height});
  drawn = posted = -1;
  return true;
}

/* A picture of ours over all of IMAGE. */
static void stretch(const struct panel *panel, const uint32_t *picture) {
  const int w = panel_pixels(panel->width, panel->density),
            h = panel_pixels(panel->height, panel->density),
            iw = image_width(panel), ih = image_height(panel);
  if (w == iw && h == ih) {
    memcpy(pixels, picture, pixels_size);
    return;
  }
  for (int y = 0; y < ih; y++)
    for (int x = 0; x < iw; x++)
      pixels[y * (iw + PAD) + x] = picture[y * h / ih * (w + PAD) + x * w / iw];
}

/* TURN_TO: the panel turns half a second after the start, as a phone would. */
static void turn_now(int fd, void *data) {
  struct panel *panel = data;
  uint64_t expired;
  if (read(fd, &expired, sizeof(expired)) < 0)
    return;
  view(panel, atoi(getenv("TURN_TO")), panel->zoom);
}

/* What zygone does on a phone for a line in the guest's control pipe. */
static void setting(void *data, int kind, int value) {
  struct panel *panel = data;
  if (kind == CONTROL_MOUSE)
    server_mouse_speed(server, value);
  if (kind == CONTROL_TOUCHPAD)
    server_touchpad(server, value);
  if (kind == CONTROL_TURN)
    view(panel, value, panel->zoom);
  if (kind == CONTROL_AUTO)
    server_auto(server, value);
  if (kind == CONTROL_TURNS)
    server_turns(server, value);
  if (kind == CONTROL_ZOOM)
    view(panel, panel->turn, value);
  if (kind == CONTROL_REFRESH) {
    panel->hz = value;
    server_resized(server);
  }
  if (kind == CONTROL_BUTTON)
    server_menu_place(server, value);
  if (kind == CONTROL_HINTED) {
    printf("hinted %d\n", value);
    fflush(stdout);
  }
  if (kind == CONTROL_BRIGHTNESS) { /* the panel's own, which zygone sets */
    printf("brightness %d\n", value);
    fflush(stdout);
    server_brightness(server, value);
  }
  if (kind == CONTROL_CUTOUT) {
    panel_camera(panel, value);
    view(panel, panel->turn, panel->zoom);
  }
}

/* MENU: Zygone's keyboard, menu, button and pointer, laid over the picture as
 * SurfaceFlinger would, in that order from the bottom. */
struct overlay {
  uint32_t *image;
  int width, height, x, y; /* the picture's size, the panel's place */
  double density;          /* the picture's pixels to the panel's one */
};
static struct overlay overlays[4]; /* the keyboard, menu, button, pointer */

static void lay(const struct panel *panel, const struct overlay *o) {
  const int stride = panel->width + PAD;
  const int w = (int)lround(o->width / o->density),
            h = (int)lround(o->height / o->density);
  for (int row = 0; row < h; row++)
    for (int i = 0; i < w; i++) {
      const int x = o->x + i, y = o->y + row;
      const int sx = (int)(i * o->density), sy = (int)(row * o->density);
      if (x < 0 || y < 0 || x >= panel->width || y >= panel->height ||
          sx >= o->width || sy >= o->height)
        continue;
      const uint32_t over = o->image[sy * o->width + sx], a = over >> 24;
      uint32_t *under = &pixels[y * stride + x], out = 0;
      for (int shift = 0; shift < 32; shift += 8) /* premultiplied */
        out |= ((over >> shift & 0xff) +
                (*under >> shift & 0xff) * (255 - a) / 255)
               << shift;
      *under = out;
    }
}

static void lay_menu(const struct panel *panel) {
  for (int i = 0; i < 4; i++)
    lay(panel, &overlays[i]);
}

/* As SurfaceFlinger takes a layer: new pixels, the same ones moved, or none. */
static void put(struct panel *panel, struct overlay *o, const uint32_t *image,
                int width, int height, int x, int y, double density) {
  if (image || !width) {
    free(o->image);
    *o = (struct overlay){0};
  }
  if (image && width) {
    o->image = malloc((size_t)width * (size_t)height * 4);
    memcpy(o->image, image, (size_t)width * (size_t)height * 4);
    o->width = width;
    o->height = height;
  }
  o->x = x;
  o->y = y;
  o->density = density > 0 ? density : 1;
  if (posted >= 0)
    stretch(panel, pictures[posted]);
  lay_menu(panel);
}

static void keyboard(struct panel *panel, const uint32_t *image, int width,
                     int height, int x, int y, double density) {
  put(panel, &overlays[0], image, width, height, x, y, density);
}

/* The one picture there is. It has what the menu drew last, so that one that
 * does not draw all that is different is seen. */
static struct overlay made;
static uint32_t has;
static bool menu_canvas(struct panel *panel, int width, int height, bool spare,
                        struct canvas *canvas, uint32_t *number) {
  (void)panel;
  if (spare)
    return false;
  if (made.width != width || made.height != height) {
    free(made.image);
    made = (struct overlay){.image = malloc((size_t)width * (size_t)height * 4),
                            .width = width,
                            .height = height};
    has = 0;
  }
  *canvas = (struct canvas){made.image, width, height};
  *number = has;
  return true;
}
static void menu(struct panel *panel, const struct sheet *sheet) {
  struct overlay *o = &overlays[1];
  if (!sheet) {
    free(made.image);
    made = (struct overlay){0};
  } else if (sheet->number) {
    has = sheet->number;
    menus++;
  }
  *o = made;
  if (!sheet || sheet->hidden)
    *o = (struct overlay){0};
  o->density = sheet ? panel->zoom / 100.0 : 1;
  if (posted >= 0)
    stretch(panel, pictures[posted]);
  lay_menu(panel);
}

static void button(struct panel *panel, const uint32_t *image, int width,
                   int height, int x, int y, double density) {
  put(panel, &overlays[2], image, width, height, x, y, density);
}

static void pointer(struct panel *panel, const uint32_t *image, int width,
                    int height, int x, int y, double density) {
  put(panel, &overlays[3], image, width, height, x, y, density);
}

/* SIGUSR2, as zygone's CONTROL_HIDE and then CONTROL_SHOW: Android's UI over a
 * guest that stays, and back. While hidden the touchscreen is Android's: what
 * comes then is thrown away. keeper holds the fifo open, so writers never wait
 * for a reader. */
static const char *touch_path;
static int touch_keeper = -1, touch_max_x, touch_max_y;
static bool hidden;

/* BY_FD: as zygone's root side on a phone, which accepts each client itself
 * and hands the connection over. */
static unsigned long by_fd;

static void hand_over(int listen_fd, void *data) {
  (void)data;
  const int fd = accept4(listen_fd, NULL, NULL, SOCK_CLOEXEC);
  if (fd >= 0 && server_add_client(server, fd))
    by_fd++;
}

static void hide_or_show(int fd, void *data) {
  (void)data;
  struct signalfd_siginfo info;
  if (read(fd, &info, sizeof(info)) != (ssize_t)sizeof(info))
    return;
  hidden = !hidden;
  if (hidden) {
    server_hide(server);
    return;
  }
  char drop[256];
  while (touch_keeper >= 0 && read(touch_keeper, drop, sizeof(drop)) > 0) {
  }
  /* As on a phone: zygone grabs the touchscreen on a new descriptor, and the
   * old one gets nothing then, so the new one has to be taken. */
  const int touch =
      touch_path ? open(touch_path, O_RDWR | O_NONBLOCK | O_CLOEXEC) : -1;
  if (touch >= 0 && !server_add_touch(server, touch, touch_max_x, touch_max_y,
                                      getenv("PRESSURE") != NULL)) {
    fprintf(stderr, "the touchscreen given again was refused\n");
    exit(1);
  }
  server_show(server);
}

/* VOLUME: the phone's volume keys tapped 1.5 seconds in, as zygone's
 * CONTROL_VOLUME does, and its power key, as CONTROL_POWER does. */
static void volume_taps(int fd, void *data) {
  (void)data;
  uint64_t expired;
  if (read(fd, &expired, sizeof(expired)) < 0)
    return;
  server_volume(server, true);
  server_volume(server, false);
  server_lock_key(server);
}

static void leave(void *data) {
  (void)data;
  puts("leave");
  fflush(stdout);
}

/* MONITOR: one is plugged in, and "on" is with the guest there. "Move" in the
 * menu goes there and back, hidden in between as android.c does it. */
static bool on_monitor;
static void opened(void *data, bool there) {
  (void)data;
  if (!there)
    return;
  server_monitor(server, getenv("MONITOR") != NULL, on_monitor);
  server_takeover(server, getenv("TAKEOVER") != NULL);
}
static void move(void *data) {
  server_sleep(server);
  on_monitor = !on_monitor;
  puts(on_monitor ? "moved to the monitor" : "moved to the phone");
  fflush(stdout);
  opened(data, true);
  server_show(server);
}

/* A cursor's layer over a copied picture, which has the cursor in it, is a
 * second cursor (seen on the S10). */
static bool cursor_up;
static int layers_up; /* pictures the last show() put up */

static void post(struct panel *panel) {
  if (cursor_up && !layers_up) {
    puts("FAILED: a cursor layer over a copied picture, a second cursor");
    exit(1);
  }
  stretch(panel, pictures[drawn]);
  if (posted >= 0)
    ring_back(&ring, posted);
  posted = drawn;
  frames++;
  lay_menu(panel);
}

/* A dma-buf it shows, mapped. */
struct adopted {
  const uint32_t *pixels;
  size_t size; /* bytes mapped */
  int width, height;
};

/* What the panel reads until it gives it back, with sums of it to see that
 * nobody draws into it before that. */
struct reading {
  int count;
  const uint32_t *pixels[MAX_SHOWN];
  size_t size[MAX_SHOWN]; /* pixels */
  uint32_t sum[MAX_SHOWN];
};
static struct reading front;
static int released_write;
static unsigned long shows, stacked; /* stacked: of more than one picture */
static unsigned long copied;         /* drawn by "our GPU" first: GPU */

static uint32_t sum(const uint32_t *pixels, size_t count) {
  uint32_t total = 0;
  for (size_t i = 0; i < count; i++)
    total = total * 31 + pixels[i];
  return total;
}

static void *give_back(void *data) {
  struct reading *was = data;
  const char *late = getenv("RELEASE_MS");
  usleep(late ? (useconds_t)atoi(late) * 1000 : 8000);
  for (int i = 0; i < was->count; i++)
    if (sum(was->pixels[i], was->size[i]) != was->sum[i]) {
      puts("FAILED: drawn into while it was on the screen");
      exit(1);
    }
  if (write(released_write, "", 1) != 1)
    perror("give back");
  free(was);
  return NULL;
}

/* GPU: what a phone's GPU copied is read until the fence it gave, an eventfd
 * here written READ_MS later, and checked not to be drawn into before. */
struct read {
  int fence;
  struct reading was;
};

static void *read_back(void *data) {
  struct read *r = data;
  const char *late = getenv("READ_MS");
  usleep(late ? (useconds_t)atoi(late) * 1000 : 4000);
  for (int i = 0; i < r->was.count; i++)
    if (sum(r->was.pixels[i], r->was.size[i]) != r->was.sum[i]) {
      puts("FAILED: drawn into while our GPU copied it");
      exit(1);
    }
  const uint64_t one = 1;
  if (write(r->fence, &one, sizeof(one)) != sizeof(one))
    perror("read back");
  close(r->fence);
  free(r);
  return NULL;
}

/* A GPU that takes FENCE_MS for everything, and tells it by a fence of its own,
 * not on the dma-buf: Adreno's. */
static int any_fence(struct panel *panel) {
  (void)panel;
  const int fence = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC);
  const int ms = atoi(getenv("FENCE_MS"));
  const struct itimerspec when = {
      .it_value = {ms / 1000, ms % 1000 * 1000000L}};
  timerfd_settime(fence, 0, &when, NULL);
  return fence;
}

static void *adopt(struct panel *panel, int fd, bool whole, int width,
                   int height, int stride) {
  (void)panel;
  const size_t size = (size_t)stride * (size_t)height;
  void *map = mmap(NULL, size, PROT_READ, MAP_SHARED, fd, 0);
  struct adopted *made = NULL;
  if (map != MAP_FAILED && whole && stride == width * 4 &&
      (made = malloc(sizeof(*made))))
    *made = (struct adopted){map, size, width, height};
  else if (map != MAP_FAILED)
    munmap(map, size);
  return made;
}

static void forget(struct panel *panel, void *picture) {
  (void)panel;
  struct adopted *a = picture;
  munmap((void *)a->pixels, a->size);
  free(a);
}

/* As SurfaceFlinger does, which ends the process for a rectangle the wrong way
 * round: so the tests do too. */
static void valid(struct rect r, const char *what) {
  if (r.x2 < r.x1 || r.y2 < r.y1) {
    fprintf(stderr, "FAILED: %s is %d,%d %d,%d\n", what, r.x1, r.y1, r.x2,
            r.y2);
    abort();
  }
}

/* Each picture's from, stretched over its to, on black: the window under the
 * layers is black. */
static bool show(struct panel *panel, struct shown *stack, int count,
                 int *read) {
  const int width = image_width(panel), height = image_height(panel),
            stride = width + PAD, zoom = getenv("GLASS") ? panel->zoom : 100;
  *read = -1;
  /* LAYERS: a phone that takes no more than that many, to test the copy. */
  if (getenv("LAYERS") && count > atoi(getenv("LAYERS")))
    return false;
  struct reading *before = malloc(sizeof(*before));
  if (!before)
    return false;
  *before = front;
  front.count = count;
  /* With none, what lock() drew shows again, and post() put it there. */
  for (int y = 0; count && y < height; y++)
    for (int x = 0; x < width; x++)
      pixels[y * stride + x] = 0xff000000u;
  for (int i = 0; i < count; i++) {
    const struct adopted *a = stack[i].picture;
    const struct rect from = stack[i].from,
                      to = {panel_pixels(stack[i].to.x1, zoom),
                            panel_pixels(stack[i].to.y1, zoom),
                            panel_pixels(stack[i].to.x2, zoom),
                            panel_pixels(stack[i].to.y2, zoom)};
    valid(from, "a picture's part");
    valid(to, "a picture's place");
    if (stack[i].fence >= 0)
      close(stack[i].fence);
    front.pixels[i] = a->pixels;
    front.size[i] = (size_t)a->width * (size_t)a->height;
    front.sum[i] = sum(a->pixels, front.size[i]);
    stack[i].copied = getenv("GPU") && !stack[i].opaque;
    const int64_t tw = (int64_t)to.x2 - to.x1, th = (int64_t)to.y2 - to.y1;
    for (int y = to.y1 < 0 ? 0 : to.y1; y < to.y2 && y < height; y++)
      for (int x = to.x1 < 0 ? 0 : to.x1; x < to.x2 && x < width; x++) {
        const int64_t sx = from.x1 +
                           (x - (int64_t)to.x1) * (from.x2 - from.x1) / tw,
                      sy = from.y1 +
                           (y - (int64_t)to.y1) * (from.y2 - from.y1) / th;
        if (sx < 0 || sy < 0 || sx >= a->width || sy >= a->height)
          continue;
        uint32_t p = a->pixels[sy * a->width + sx];
        p = (p & 0xff00ff00u) | (p & 0xff) << 16 | (p >> 16 & 0xff);
        uint32_t *under = &pixels[y * stride + x];
        if (stack[i].opaque) {
          *under = p | 0xff000000u;
          continue;
        }
        /* render.c's over(): premultiplied, rounded, so a layer and a copy
         * come out alike */
        const uint32_t keep = 255 - (p >> 24);
        uint32_t rb = (*under & 0xff00ff) * keep + 0x800080,
                 ga = (*under >> 8 & 0xff00ff) * keep + 0x800080;
        rb = (rb + (rb >> 8 & 0xff00ff)) >> 8 & 0xff00ff;
        ga = (ga + (ga >> 8 & 0xff00ff)) & 0xff00ff00u;
        *under = p + (rb | ga);
      }
  }
  shows += count > 0;
  stacked += count > 1;
  layers_up = count;
  /* What was copied is read until the fence, not until it is given back. */
  struct read *r = NULL;
  for (int i = 0, kept = 0; i < count; i++) {
    if (!stack[i].copied) {
      front.pixels[kept] = front.pixels[i];
      front.size[kept] = front.size[i];
      front.sum[kept++] = front.sum[i];
      continue;
    }
    if (!r && (r = calloc(1, sizeof(*r))) &&
        (r->fence = eventfd(0, EFD_CLOEXEC)) < 0) {
      free(r);
      return false;
    }
    if (!r)
      return false;
    r->was.pixels[r->was.count] = front.pixels[i];
    r->was.size[r->was.count] = front.size[i];
    r->was.sum[r->was.count++] = front.sum[i];
    copied++;
  }
  front.count -= r ? r->was.count : 0;
  if (r) {
    pthread_t reader;
    *read = dup(r->fence);
    if (*read < 0 || pthread_create(&reader, NULL, read_back, r) != 0 ||
        pthread_detach(reader) != 0)
      return false;
  }
  pthread_t thread;
  return pthread_create(&thread, NULL, give_back, before) == 0 &&
         pthread_detach(thread) == 0;
}

static void cursor(struct panel *panel, const uint32_t *image, int width,
                   int height, int x, int y, double density) {
  static int last_width, last_height;
  (void)panel;
  (void)x;
  (void)y;
  (void)density;
  if (image && width) {
    printf("cursor %dx%d\n", width, height);
    fflush(stdout);
    last_width = width;
    last_height = height;
  } else if (width && (width != last_width || height != last_height)) {
    puts("FAILED: another size for the cursor's old pixels");
    exit(1);
  }
  cursor_up = width > 0;
}

static void picture(void *data) {
  (void)data;
  puts("picture");
  fflush(stdout);
  server_show(server);
}

/* A refresh every 1 / HZ seconds, counted from when the clock began. */
static void vsync(struct panel *panel) {
  const char *slow = getenv("VSYNC_MS");
  const int64_t period =
      slow ? atoi(slow) * INT64_C(1000000) : 1000000000 / panel->hz;
  if (!period)
    return;
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  const int64_t next =
      ((int64_t)now.tv_sec * 1000000000 + now.tv_nsec) / period * period +
      period;
  const struct itimerspec at = {
      .it_value = {next / 1000000000, next % 1000000000}};
  timerfd_settime(panel->vsync_fd, TFD_TIMER_ABSTIME, &at, NULL);
}

int main(int argc, char **argv) {
  if (argc < 6 || argc > 8) {
    fprintf(stderr,
            "usage: %s SOCKET WIDTH HEIGHT HZ IMAGE [TOUCH_FIFO "
            "[DEVICE_FIFO]]\n",
            argv[0]);
    return 2;
  }
  struct panel panel = {
      .hz = atoi(argv[4]),
      .top = getenv("TOP") ? atoi(getenv("TOP")) : 0,
      .camera = getenv("TOP") ? atoi(getenv("TOP")) : 0,
      .glass = {atoi(argv[2]), atoi(argv[3]), 70, 150},
      .gpu = makedev(226, 128),
      .lock = lock,
      .post = post,
      .dense = dense,
      .vsync = vsync,
      .vsync_fd = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC | TFD_NONBLOCK)};
  if (getenv("MENU")) {
    panel.menu_canvas = menu_canvas;
    panel.menu = menu;
    panel.button = button;
    panel.pointer = pointer;
    panel.keyboard = keyboard;
  }
  /* WIDTH and HEIGHT are the glass's; the guest sees them turned and zoomed. */
  panel_view(&panel, getenv("TURN") ? atoi(getenv("TURN")) : 0,
             getenv("ZOOM") ? atoi(getenv("ZOOM")) : 100);
  const int glass_w = panel.glass.width, glass_h = panel.glass.height;
  if (getenv("FENCE_MS"))
    panel.any_fence = any_fence;
  int ends[2];
  if (getenv("DIRECT") && pipe2(ends, O_CLOEXEC | O_NONBLOCK) == 0) {
    panel.adopt = adopt;
    panel.forget = forget;
    panel.show = show;
    panel.cursor = cursor;
    panel.released_fd = ends[0];
    released_write = ends[1];
  }
  /* Room for either way round when the panel will turn, and for the smallest
   * zoom when a pipe may ask for it. */
  int most = panel.width > panel.height ? panel.width : panel.height;
  if (getenv("CONTROL") || getenv("MENU"))
    most = most * 100 / ZOOM_LEAST;
  /* Zoomed in, a dense picture is as large as the glass. */
  if (glass_w > most || glass_h > most)
    most = glass_w > glass_h ? glass_w : glass_h;
  const size_t size = (size_t)(most + PAD) * (size_t)most * 4;
  pixels_size =
      (size_t)(image_width(&panel) + PAD) * (size_t)image_height(&panel) * 4;
  ring_init(&ring, (struct rect){0, 0, panel.width, panel.height});
  for (int i = 0; i < RING_SIZE; i++)
    if (!(pictures[i] = calloc(1, size)))
      return 1;
  const int image = open(argv[5], O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
  if (image < 0 || ftruncate(image, (off_t)size) < 0 ||
      (pixels = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, image,
                     0)) == MAP_FAILED) {
    perror(argv[5]);
    return 1;
  }
  struct sockaddr_un address = {.sun_family = AF_UNIX};
  strncpy(address.sun_path, argv[1], sizeof(address.sun_path) - 1);
  unlink(argv[1]);
  const int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if (fd < 0 || bind(fd, (struct sockaddr *)&address, sizeof(address)) < 0 ||
      listen(fd, 16) < 0) {
    perror(argv[1]);
    return 1;
  }
  server = server_create(getenv("BY_FD") ? -1 : fd, &panel,
                         &(struct server_events){.picture = picture,
                                                 .setting = setting,
                                                 .leave = leave,
                                                 .menu = opened,
                                                 .move = move,
                                                 .data = &panel,
                                                 .empty_ms = 2000});
  if (!server)
    return 1;
  if (getenv("MENU"))
    server_brightness(server, 60);
  on_monitor = getenv("MONITOR") && !strcmp(getenv("MONITOR"), "on");
  opened(NULL, true);
  if (argc >= 7) {
    /* Read and write, so the server never sees the end of the fifo between two
     * writers. */
    const int touch = open(argv[6], O_RDWR | O_NONBLOCK | O_CLOEXEC);
    /* A fifo answers no ioctl, so the test says whether it has pressure. */
    if (touch < 0 ||
        !server_add_touch(server, touch, glass_w - 1, panel.top + glass_h - 1,
                          getenv("PRESSURE") != NULL)) {
      perror(argv[6]);
      return 1;
    }
    touch_path = argv[6];
    touch_keeper = open(argv[6], O_RDWR | O_NONBLOCK | O_CLOEXEC);
    touch_max_x = glass_w - 1;
    touch_max_y = panel.top + glass_h - 1;
  }
  if (getenv("BY_FD")) /* server_watch() has room for one */
    server_watch(server, fd, hand_over, NULL);
  if (getenv("VOLUME")) { /* after the window is there */
    const int timer = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC);
    timerfd_settime(
        timer, 0,
        &(struct itimerspec){.it_value = {.tv_sec = 1, .tv_nsec = 500000000}},
        NULL);
    server_watch(server, timer, volume_taps, NULL);
  }
  if (getenv("HIDE")) { /* server_watch() has room for one */
    sigset_t usr2;
    sigemptyset(&usr2);
    sigaddset(&usr2, SIGUSR2);
    sigprocmask(SIG_BLOCK, &usr2, NULL);
    server_watch(server, signalfd(-1, &usr2, SFD_CLOEXEC), hide_or_show, NULL);
  }
  if (argc == 8 &&
      !server_add_device(server, open(argv[7], O_RDWR | O_NONBLOCK | O_CLOEXEC),
                         true, true)) {
    perror(argv[7]);
    return 1;
  }
  if (getenv("PAD") &&
      !server_add_pad(server,
                      open(getenv("PAD"), O_RDWR | O_NONBLOCK | O_CLOEXEC),
                      &(struct touchpad){.x = 100,
                                         .y = 50,
                                         .width = 2 * glass_w,
                                         .height = 2 * glass_w,
                                         .width_mm = 70,
                                         .height_mm = 70,
                                         .clickpad = 1,
                                         .pressure = 1})) {
    perror(getenv("PAD"));
    return 1;
  }
  if (getenv("PEN") &&
      !server_add_pen(server,
                      open(getenv("PEN"), O_RDWR | O_NONBLOCK | O_CLOEXEC),
                      &(struct pen){100, 50, 2 * glass_w - 1,
                                    2 * (panel.top + glass_h) - 1})) {
    perror(getenv("PEN"));
    return 1;
  }
  if (getenv("CONTROL")) {
    const int control =
        open(getenv("CONTROL"), O_RDWR | O_NONBLOCK | O_CLOEXEC);
    if (control < 0) {
      perror(getenv("CONTROL"));
      return 1;
    }
    server_settings(server, control);
  }
  if (getenv("SPEED"))
    server_mouse_speed(server, atoi(getenv("SPEED")));
  server_touchpad(server, getenv("TOUCHPAD") != NULL);
  if (getenv("TURN_TO")) {
    const int timer = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC);
    timerfd_settime(timer, 0,
                    &(struct itimerspec){.it_value = {.tv_nsec = 500000000}},
                    NULL);
    server_watch(server, timer, turn_now, &panel);
  }
  server_run(server);
  server_destroy(server);
  printf("frames %lu, without a copy %lu, menu pictures %lu, stacked %lu, "
         "copied by the GPU %lu\n",
         frames, shows, menus, stacked, copied);
  if (getenv("BY_FD"))
    printf("clients by fd %lu\n", by_fd);
  return 0;
}
