/* Copyright (C) 2026 ravindu644 <droidcasts@protonmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "clawd.h"

#include "splash.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#include <wayland-client.h>
#include <xdg-shell-client-protocol.h>

#define COLS 17
#define ROWS 5

/* '#' body, 'o' eye, '.' background. A cell is a terminal half-block: 5 wide,
 * 12 tall. */
static const char *const body[ROWS] = {
    "..#############..", "..##o#######o##..", "#################",
    "..#############..", "..#.#.......#.#..",
};
static const char *const legs_mid_step = "...#.#.....#.#...";

#define BACKGROUND 0x1e1e1eu
#define BODY 0xd77757u
#define EYE 0x000000u

struct clawd {
  struct wl_compositor *compositor;
  struct wl_shm *shm;
  struct xdg_wm_base *base;
  struct wl_surface *surface;
  struct frame_buffer {
    struct wl_buffer *buffer;
    uint32_t *pixels;
    bool busy, still; /* still: the splash's still part is in it */
  } buffers[3];
  uint32_t *mapped; /* all three buffers' pixels, mapped_size bytes */
  size_t mapped_size;
  int width, height, frames;
  int next_width, next_height; /* the last configure's */
  long long start_ms, length_ms;
  const char *status;
  bool failed, covered;
};

static long long now_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return ts.tv_sec * 1000LL + ts.tv_nsec / 1000000;
}

static void draw(const struct clawd *c, uint32_t *pixels, long long ms) {
  const int width = c->width, height = c->height;
  /* From the width, or the height when that is less, as on a panel turned on
   * its side: he is centred, and a hop lifts him a row, so ROWS rows and a row
   * on each side must fit. */
  const int by_height = height * 5 / (12 * (ROWS + 2));
  const int cell_w = width / 27 < by_height ? width / 27 : by_height,
            cell_h = cell_w * 12 / 5;
  const int range = width > COLS * cell_w ? width - COLS * cell_w : 0;

  /* walk: there and back in 8 s; hop: 0.5 s each, one leg swap per hop; blink:
   * 150 ms every 3 s */
  const int walk = (int)(ms % 8000);
  const int left = range * (walk < 4000 ? walk : 8000 - walk) / 4000;
  const int hop = (int)(ms % 500);
  const int top = (height - ROWS * cell_h) / 2 -
                  cell_h * 4 * hop * (500 - hop) / (500 * 500);
  const bool blink = ms % 3000 < 150;

  for (int y = 0; y < height; y++) {
    uint32_t *line = pixels + (size_t)y * (size_t)width;
    const int row = y < top || cell_h == 0 ? ROWS : (y - top) / cell_h;
    if (row < ROWS && y > 0 && y > top && (y - top) % cell_h != 0) {
      memcpy(line, line - width,
             (size_t)width * 4); /* every line of a cell is the same */
      continue;
    }
    for (int x = 0; x < width; x++)
      line[x] = BACKGROUND;
    if (row >= ROWS)
      continue;
    const char *cells =
        row == ROWS - 1 && ms / 500 % 2 ? legs_mid_step : body[row];
    for (int x = 0; x < COLS * cell_w; x++)
      if (cells[x / cell_w] != '.')
        line[left + x] = cells[x / cell_w] == 'o' && !blink ? EYE : BODY;
  }
}

static void buffer_release(void *data, struct wl_buffer *buffer) {
  (void)buffer;
  ((struct frame_buffer *)data)->busy = false;
}

static const struct wl_buffer_listener buffer_listener = {.release =
                                                              buffer_release};

static void drop_buffers(struct clawd *c) {
  for (int i = 0; i < 3; i++)
    if (c->buffers[i].buffer)
      wl_buffer_destroy(c->buffers[i].buffer);
  if (c->mapped)
    munmap(c->mapped, c->mapped_size);
  memset(c->buffers, 0, sizeof(c->buffers));
  c->mapped = NULL;
}

static bool make_buffers(struct clawd *c) {
  const size_t size = (size_t)c->width * (size_t)c->height * 4,
               total = size * 3;
  if (total > INT32_MAX)
    return false;
  const int fd = memfd_create("clawd", MFD_CLOEXEC);
  if (fd < 0 || ftruncate(fd, (off_t)total) < 0) {
    perror("memfd");
    return false;
  }
  uint32_t *pixels =
      mmap(NULL, total, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
  if (pixels == MAP_FAILED) {
    perror("mmap");
    close(fd);
    return false;
  }
  c->mapped = pixels;
  c->mapped_size = total;
  struct wl_shm_pool *pool = wl_shm_create_pool(c->shm, fd, (int)total);
  for (int i = 0; i < 3; i++) {
    c->buffers[i].pixels = pixels + (size_t)i * size / 4;
    c->buffers[i].buffer = wl_shm_pool_create_buffer(
        pool, (int)((size_t)i * size), c->width, c->height, c->width * 4,
        WL_SHM_FORMAT_XRGB8888);
    wl_buffer_add_listener(c->buffers[i].buffer, &buffer_listener,
                           &c->buffers[i]);
  }
  wl_shm_pool_destroy(pool);
  close(fd);
  return true;
}

static void show_frame(struct clawd *c);

static void frame_done(void *data, struct wl_callback *callback,
                       uint32_t time) {
  (void)time;
  wl_callback_destroy(callback);
  show_frame(data);
}

static const struct wl_callback_listener frame_listener = {.done = frame_done};

/* Draws into a free buffer and attaches it, for the next commit. */
static void put_frame(struct clawd *c) {
  struct frame_buffer *free_buffer = NULL;
  for (int i = 0; i < 3 && !free_buffer; i++)
    if (!c->buffers[i].busy)
      free_buffer = &c->buffers[i];
  if (free_buffer && c->status) {
    /* Only the bar changes: the rest is drawn once into each buffer. */
    const long long ms = now_ms() - c->start_ms;
    const bool first = !free_buffer->still;
    if (first)
      splash_still(free_buffer->pixels, c->width, c->height, c->status);
    free_buffer->still = true;
    int y, lines;
    splash_bar(free_buffer->pixels, c->width, c->height,
               1 - (double)ms / (double)c->length_ms, &y, &lines);
    if (first) {
      y = 0;
      lines = c->height;
    }
    free_buffer->busy = true;
    wl_surface_attach(c->surface, free_buffer->buffer, 0, 0);
    wl_surface_damage_buffer(c->surface, 0, y, c->width, lines);
    c->frames++;
  } else if (free_buffer) {
    draw(c, free_buffer->pixels, now_ms() - c->start_ms);
    free_buffer->busy = true;
    wl_surface_attach(c->surface, free_buffer->buffer, 0, 0);
    wl_surface_damage_buffer(c->surface, 0, 0, INT32_MAX, INT32_MAX);
    c->frames++;
  }
}

static void show_frame(struct clawd *c) {
  put_frame(c);
  wl_callback_add_listener(wl_surface_frame(c->surface), &frame_listener, c);
  wl_surface_commit(c->surface);
}

static void toplevel_configure(void *data, struct xdg_toplevel *toplevel,
                               int width, int height, struct wl_array *states) {
  (void)toplevel;
  struct clawd *c = data;
  const uint32_t *state;
  c->covered = true;
  wl_array_for_each(state, states) if (*state == XDG_TOPLEVEL_STATE_ACTIVATED)
      c->covered = false;
  if (width > 0 && height > 0) {
    c->next_width = width;
    c->next_height = height;
  }
}

static void toplevel_close(void *data, struct xdg_toplevel *toplevel) {
  (void)toplevel;
  ((struct clawd *)data)->failed = true;
}

static const struct xdg_toplevel_listener toplevel_listener = {
    .configure = toplevel_configure, .close = toplevel_close};

static void surface_configure(void *data, struct xdg_surface *surface,
                              uint32_t serial) {
  struct clawd *c = data;
  xdg_surface_ack_configure(surface, serial);
  const bool first = !c->buffers[0].buffer;
  /* A turned or zoomed panel comes as a new size: Clawd fills it. */
  if (!first && c->next_width == c->width && c->next_height == c->height)
    return;
  if (c->next_width > 0) {
    c->width = c->next_width;
    c->height = c->next_height;
  }
  drop_buffers(c);
  if (c->width < 27 || !make_buffers(c)) {
    c->failed = true;
    return;
  }
  if (!first) {
    /* The old pictures are gone: the new size goes up at once, and the frame
     * callback that is waiting carries on from there. */
    put_frame(c);
    wl_surface_commit(c->surface);
    return;
  }
  c->start_ms = now_ms();
  show_frame(c);
}

static const struct xdg_surface_listener surface_listener = {
    .configure = surface_configure};

static void ping(void *data, struct xdg_wm_base *base, uint32_t serial) {
  (void)data;
  xdg_wm_base_pong(base, serial);
}

static const struct xdg_wm_base_listener base_listener = {.ping = ping};

static void global(void *data, struct wl_registry *registry, uint32_t name,
                   const char *interface, uint32_t version) {
  struct clawd *c = data;
  if (!strcmp(interface, wl_compositor_interface.name) && version >= 4)
    c->compositor =
        wl_registry_bind(registry, name, &wl_compositor_interface, 4);
  else if (!strcmp(interface, wl_shm_interface.name))
    c->shm = wl_registry_bind(registry, name, &wl_shm_interface, 1);
  else if (!strcmp(interface, xdg_wm_base_interface.name))
    c->base = wl_registry_bind(registry, name, &xdg_wm_base_interface, 1);
}

static void global_remove(void *data, struct wl_registry *registry,
                          uint32_t name) {
  (void)data;
  (void)registry;
  (void)name;
}

static const struct wl_registry_listener registry_listener = {
    .global = global, .global_remove = global_remove};

int clawd_run(const char *socket, int seconds, const char *status) {
  struct clawd c = {.length_ms = seconds * 1000LL, .status = status};
  struct wl_display *display = wl_display_connect(socket);
  if (!display) {
    perror(socket);
    return 1;
  }
  wl_registry_add_listener(wl_display_get_registry(display), &registry_listener,
                           &c);
  if (wl_display_roundtrip(display) < 0 || !c.compositor || !c.shm || !c.base) {
    fprintf(stderr, "%s is not a usable Wayland screen\n", socket);
    return 1;
  }
  xdg_wm_base_add_listener(c.base, &base_listener, &c);
  c.surface = wl_compositor_create_surface(c.compositor);
  struct xdg_surface *xdg = xdg_wm_base_get_xdg_surface(c.base, c.surface);
  struct xdg_toplevel *toplevel = xdg_surface_get_toplevel(xdg);
  xdg_surface_add_listener(xdg, &surface_listener, &c);
  xdg_toplevel_add_listener(toplevel, &toplevel_listener, &c);
  xdg_toplevel_set_title(toplevel, "Clawd");
  wl_surface_commit(c.surface);

  while (!c.failed && !(c.status && c.covered) &&
         (!c.start_ms || now_ms() - c.start_ms < c.length_ms))
    if (wl_display_dispatch(display) < 0) {
      fprintf(stderr, "the screen went away\n");
      return 1;
    }
  const double elapsed = (double)(now_ms() - c.start_ms) / 1000;
  printf("%dx%d, %d frames, %.1f fps\n", c.width, c.height, c.frames,
         c.frames / elapsed);
  wl_display_disconnect(display);
  return c.failed;
}
