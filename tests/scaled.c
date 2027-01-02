/* Copyright (C) 2026 ravindu644 <droidcasts@protonmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later */
/* A window that draws at twice its size, like a scaled KWin. It has to fill the
 * panel pixel for pixel, and to be touched in its own units. usage: scaled
 * SOCKET IMAGE TOUCH_FIFO DEVICE_FIFO WIDTH HEIGHT [dmabuf | direct | four |
 * pad | hwpad | pen [TURN ZOOM TOP] | small]
 *
 * With dmabuf its picture is in one, like a GPU's. With direct nothing is on
 * top of it, so it can be shown without a copy, and it draws into two in turns.
 * With kwin it is a nested KWin 6.6 or later: a black single pixel stretched
 * over its window and its picture on a subsurface above, in ARGB8888 with ARGB
 * set, and with kwin overlay a window KWin put on its overlay above that: see
 * through but for two pixels, so it has to be blended. With four it is a
 * desktop on wlroots: it draws when it is told to, into one of four, and has no
 * fifth. With pad the server was started with TOUCHPAD, and the fingers are a
 * laptop's. With small it comes at a size of its own first, as a desktop on
 * wlroots does. With viewport [dmabuf] it is stretched and cropped by
 * wp_viewporter, as a nested KWin and Xwayland ask. With pixel it is one pixel
 * of one colour, stretched, with a see-through one on it. With under Zygone's
 * keyboard is up, and a dma-buf window covers an shm one above it; with under
 * tall the shm one still reaches under the keyboard. With sharp ZOOM [dmabuf
 * [CONTROL]] WIDTH and HEIGHT are the glass's and so is IMAGE: a window that
 * listens to wp_fractional_scale_v1 has to come out pixel for pixel. */
#include "../src/server/menu.h"
#include "../src/server/osk.h"
#include "../src/server/ring.h"

#include <fcntl.h>
#include <fractional-scale-v1-client-protocol.h>
#include <linux-dmabuf-client-protocol.h>
#include <linux/input.h>
#include <linux/udmabuf.h>
#include <pointer-gestures-unstable-v1-client-protocol.h>
#include <presentation-time-client-protocol.h>
#include <signal.h>
#include <single-pixel-buffer-v1-client-protocol.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/sysmacros.h>
#include <unistd.h>
#include <viewporter-client-protocol.h>
#include <wayland-client.h>
#include <xdg-shell-client-protocol.h>

#define PAD 16 /* of the fake panel's rows */
#define SCALE 2

static struct wl_compositor *compositor;
static struct wl_subcompositor *subcompositor;
static struct wl_shm *shm;
static struct wl_seat *seat;
static uint32_t seat_has;
static struct xdg_wm_base *base;
static struct zwp_linux_dmabuf_v1 *dmabuf;
static struct wp_presentation *presentation;
static struct wp_viewporter *viewporter;
static struct wp_fractional_scale_manager_v1 *fractional;
static struct wp_single_pixel_buffer_manager_v1 *pixels;
static int answers, shown_answers;
static uint32_t told_refresh;
static int told_width, told_height, told_times;
static double touch_x, touch_y, mouse_x, mouse_y, wheel;
static int touch_downs, touch_ups, touch_cancels;
static int left_down, left_up, right_down, right_up, middle_down, middle_up;
static struct zwp_pointer_gestures_v1 *gestures;
/* One kind of gesture, as the client heard of it. */
struct heard {
  int begins, fingers, ends, cancels;
  double dx, dy, scale, turned;
};
static struct heard swipe, pinch, hold;

static int output_names, output_width;
static void output_geometry(void *data, struct wl_output *of, int x, int y,
                            int width_mm, int height_mm, int subpixel,
                            const char *make, const char *model,
                            int transform) {
  (void)data, (void)of, (void)x, (void)y, (void)width_mm, (void)height_mm;
  (void)subpixel, (void)make, (void)model, (void)transform;
}
static void output_mode(void *data, struct wl_output *of, uint32_t flags,
                        int width, int height, int refresh) {
  (void)data, (void)of, (void)flags, (void)height, (void)refresh;
  output_width = width;
}
static void output_done(void *data, struct wl_output *of) {
  (void)data, (void)of;
}
static void output_scale(void *data, struct wl_output *of, int scale) {
  (void)data, (void)of, (void)scale;
}
static void output_name(void *data, struct wl_output *of, const char *name) {
  (void)data, (void)of, (void)name;
  output_names++;
}
static const struct wl_output_listener output_listener = {
    output_geometry, output_mode, output_done,
    output_scale,    output_name, output_name};

static void seat_can(void *data, struct wl_seat *which, uint32_t what) {
  (void)data;
  (void)which;
  seat_has = what;
}
static const struct wl_seat_listener seat_listener = {.capabilities = seat_can};

static void global(void *data, struct wl_registry *registry, uint32_t name,
                   const char *interface, uint32_t version) {
  (void)data;
  (void)version;
  if (!strcmp(interface, wl_compositor_interface.name))
    compositor = wl_registry_bind(registry, name, &wl_compositor_interface, 4);
  else if (!strcmp(interface, wl_subcompositor_interface.name))
    subcompositor =
        wl_registry_bind(registry, name, &wl_subcompositor_interface, 1);
  else if (!strcmp(interface, wl_shm_interface.name))
    shm = wl_registry_bind(registry, name, &wl_shm_interface, 1);
  else if (!strcmp(interface, wl_seat_interface.name)) {
    seat = wl_registry_bind(registry, name, &wl_seat_interface, 1);
    wl_seat_add_listener(seat, &seat_listener, NULL);
  } else if (!strcmp(interface, xdg_wm_base_interface.name))
    base = wl_registry_bind(registry, name, &xdg_wm_base_interface, 6);
  else if (!strcmp(interface, wl_output_interface.name))
    wl_output_add_listener(
        wl_registry_bind(registry, name, &wl_output_interface, 4),
        &output_listener, NULL);
  else if (!strcmp(interface, wp_presentation_interface.name))
    presentation =
        wl_registry_bind(registry, name, &wp_presentation_interface, 1);
  else if (!strcmp(interface, wp_viewporter_interface.name))
    viewporter = wl_registry_bind(registry, name, &wp_viewporter_interface, 1);
  else if (!strcmp(interface, wp_single_pixel_buffer_manager_v1_interface.name))
    pixels = wl_registry_bind(registry, name,
                              &wp_single_pixel_buffer_manager_v1_interface, 1);
  else if (!strcmp(interface, wp_fractional_scale_manager_v1_interface.name))
    fractional = wl_registry_bind(registry, name,
                                  &wp_fractional_scale_manager_v1_interface, 1);
  else if (!strcmp(interface, zwp_pointer_gestures_v1_interface.name))
    gestures =
        wl_registry_bind(registry, name, &zwp_pointer_gestures_v1_interface, 3);
  else if (!strcmp(interface, zwp_linux_dmabuf_v1_interface.name))
    dmabuf =
        wl_registry_bind(registry, name, &zwp_linux_dmabuf_v1_interface, 4);
}
static void global_remove(void *data, struct wl_registry *registry,
                          uint32_t name) {
  (void)data;
  (void)registry;
  (void)name;
}
static const struct wl_registry_listener registry_listener = {global,
                                                              global_remove};

static void configure(void *data, struct xdg_surface *surface,
                      uint32_t serial) {
  (void)data;
  xdg_surface_ack_configure(surface, serial);
}
static const struct xdg_surface_listener surface_listener = {configure};

static void size(void *data, struct xdg_toplevel *toplevel, int width,
                 int height, struct wl_array *states) {
  (void)toplevel;
  (void)states;
  if (data)
    ++*(int *)data; /* this window's own count */
  told_times++;
  told_width = width;
  told_height = height;
}
static void closed(void *data, struct xdg_toplevel *toplevel) {
  (void)data;
  (void)toplevel;
}
static bool told_can; /* only fullscreen, and before the first size */
static void can(void *data, struct xdg_toplevel *toplevel,
                struct wl_array *what) {
  (void)data;
  (void)toplevel;
  told_can = !told_times && what->size == sizeof(uint32_t) &&
             *(uint32_t *)what->data == XDG_TOPLEVEL_WM_CAPABILITIES_FULLSCREEN;
}
static const struct xdg_toplevel_listener toplevel_listener = {
    .configure = size, .close = closed, .wm_capabilities = can};

static int popup_bottom;
static void placed(void *data, struct xdg_popup *popup, int x, int y, int width,
                   int height) {
  (void)data;
  (void)popup;
  (void)x;
  (void)width;
  popup_bottom = y + height;
}
static void dismissed(void *data, struct xdg_popup *popup) {
  (void)data;
  (void)popup;
}
static const struct xdg_popup_listener popup_listener = {
    .configure = placed, .popup_done = dismissed};

static int told_scale; /* in 120ths */
static void preferred(void *data, struct wp_fractional_scale_v1 *of,
                      uint32_t scale) {
  (void)data;
  (void)of;
  told_scale = (int)scale;
}
static const struct wp_fractional_scale_v1_listener scale_listener = {
    preferred};

static void down(void *data, struct wl_touch *touch, uint32_t serial,
                 uint32_t time, struct wl_surface *surface, int id,
                 wl_fixed_t x, wl_fixed_t y) {
  (void)data;
  (void)touch;
  (void)serial;
  (void)time;
  (void)id;
  touch_downs += surface != NULL; /* a motion comes here too, with none */
  touch_x = wl_fixed_to_double(x);
  touch_y = wl_fixed_to_double(y);
}
static void up(void *data, struct wl_touch *touch, uint32_t serial,
               uint32_t time, int id) {
  (void)data;
  (void)touch;
  (void)serial;
  (void)time;
  (void)id;
  touch_ups++;
}
static void moved(void *data, struct wl_touch *touch, uint32_t time, int id,
                  wl_fixed_t x, wl_fixed_t y) {
  down(data, touch, 0, time, NULL, id, x, y);
}
static void nothing(void *data, struct wl_touch *touch) {
  (void)data;
  (void)touch;
}
static void cancelled(void *data, struct wl_touch *touch) {
  (void)data;
  (void)touch;
  touch_cancels++;
}
static const struct wl_touch_listener touch_listener = {.down = down,
                                                        .up = up,
                                                        .motion = moved,
                                                        .frame = nothing,
                                                        .cancel = cancelled};

static void motion(void *data, struct wl_pointer *pointer, uint32_t time,
                   wl_fixed_t x, wl_fixed_t y) {
  (void)data;
  (void)pointer;
  (void)time;
  mouse_x = wl_fixed_to_double(x);
  mouse_y = wl_fixed_to_double(y);
}
static void enter(void *data, struct wl_pointer *pointer, uint32_t serial,
                  struct wl_surface *surface, wl_fixed_t x, wl_fixed_t y) {
  (void)serial;
  (void)surface;
  motion(data, pointer, 0, x, y);
}
static int mouse_leaves;
static void leave(void *data, struct wl_pointer *pointer, uint32_t serial,
                  struct wl_surface *surface) {
  (void)data;
  (void)pointer;
  (void)serial;
  (void)surface;
  mouse_leaves++;
}
static void button(void *data, struct wl_pointer *pointer, uint32_t serial,
                   uint32_t time, uint32_t which, uint32_t state) {
  (void)data;
  (void)pointer;
  (void)serial;
  (void)time;
  if (which == BTN_LEFT)
    state ? left_down++ : left_up++;
  else if (which == BTN_RIGHT)
    state ? right_down++ : right_up++;
  else if (which == BTN_MIDDLE)
    state ? middle_down++ : middle_up++;
}
static void axis(void *data, struct wl_pointer *pointer, uint32_t time,
                 uint32_t which, wl_fixed_t value) {
  (void)data;
  (void)pointer;
  (void)time;
  if (which == WL_POINTER_AXIS_VERTICAL_SCROLL)
    wheel += wl_fixed_to_double(value);
}
static const struct wl_pointer_listener pointer_listener = {.enter = enter,
                                                            .leave = leave,
                                                            .motion = motion,
                                                            .button = button,
                                                            .axis = axis};

static void heard_begin(struct heard *heard, uint32_t fingers) {
  heard->begins++;
  heard->fingers = (int)fingers;
  heard->dx = heard->dy = heard->turned = 0;
  heard->scale = 1;
}
static void swipe_begin(void *data, struct zwp_pointer_gesture_swipe_v1 *object,
                        uint32_t serial, uint32_t time, struct wl_surface *on,
                        uint32_t fingers) {
  (void)object, (void)serial, (void)time, (void)on;
  heard_begin(data, fingers);
}
static void swipe_update(void *data,
                         struct zwp_pointer_gesture_swipe_v1 *object,
                         uint32_t time, wl_fixed_t dx, wl_fixed_t dy) {
  (void)object, (void)time;
  struct heard *heard = data;
  heard->dx += wl_fixed_to_double(dx);
  heard->dy += wl_fixed_to_double(dy);
}
static void swipe_end(void *data, struct zwp_pointer_gesture_swipe_v1 *object,
                      uint32_t serial, uint32_t time, int32_t cancelled) {
  (void)object, (void)serial, (void)time;
  struct heard *heard = data;
  heard->ends++;
  heard->cancels += cancelled;
}
static const struct zwp_pointer_gesture_swipe_v1_listener swipe_listener = {
    swipe_begin, swipe_update, swipe_end};
static void pinch_begin(void *data, struct zwp_pointer_gesture_pinch_v1 *object,
                        uint32_t serial, uint32_t time, struct wl_surface *on,
                        uint32_t fingers) {
  (void)object, (void)serial, (void)time, (void)on;
  heard_begin(data, fingers);
}
static void pinch_update(void *data,
                         struct zwp_pointer_gesture_pinch_v1 *object,
                         uint32_t time, wl_fixed_t dx, wl_fixed_t dy,
                         wl_fixed_t scale, wl_fixed_t rotation) {
  (void)object, (void)time;
  struct heard *heard = data;
  heard->dx += wl_fixed_to_double(dx);
  heard->dy += wl_fixed_to_double(dy);
  heard->scale = wl_fixed_to_double(scale);
  heard->turned += wl_fixed_to_double(rotation);
}
static void pinch_end(void *data, struct zwp_pointer_gesture_pinch_v1 *object,
                      uint32_t serial, uint32_t time, int32_t cancelled) {
  (void)object;
  swipe_end(data, NULL, serial, time, cancelled);
}
static const struct zwp_pointer_gesture_pinch_v1_listener pinch_listener = {
    pinch_begin, pinch_update, pinch_end};
static void hold_begin(void *data, struct zwp_pointer_gesture_hold_v1 *object,
                       uint32_t serial, uint32_t time, struct wl_surface *on,
                       uint32_t fingers) {
  (void)object, (void)serial, (void)time, (void)on;
  heard_begin(data, fingers);
}
static void hold_end(void *data, struct zwp_pointer_gesture_hold_v1 *object,
                     uint32_t serial, uint32_t time, int32_t cancelled) {
  (void)object;
  swipe_end(data, NULL, serial, time, cancelled);
}
static const struct zwp_pointer_gesture_hold_v1_listener hold_listener = {
    hold_begin, hold_end};

/* No two neighbours look the same, so a pixel that is off by one shows. */
static int turn; /* each picture is another one */
static uint32_t pattern(int x, int y) {
  return 0xff000000u | (uint32_t)(x * 7 + y * 13 + turn * 5) % 251 << 16 |
         (uint32_t)(x % 2 * 200) << 8 | (uint32_t)(y % 2 * 200);
}

/* src/server/render.c's: premultiplied, two channels at a time, rounded. */
static uint32_t over(uint32_t src, uint32_t dst) {
  const uint32_t keep = 255 - (src >> 24);
  uint32_t rb = (dst & 0xff00ff) * keep + 0x800080,
           ga = (dst >> 8 & 0xff00ff) * keep + 0x800080;
  rb = (rb + (rb >> 8 & 0xff00ff)) >> 8 & 0xff00ff;
  ga = (ga + (ga >> 8 & 0xff00ff)) & 0xff00ff00u;
  return src + (rb | ga);
}

#define XRGB8888 0x34325258
/* With ARGB set in the environment, as KWin 6.6+ draws. */
#define ARGB8888 0x34325241

/* What KWin needs to hear before it draws with the GPU. */
static dev_t gpu;
static bool linear, done;
static void format_table(void *data, struct zwp_linux_dmabuf_feedback_v1 *f,
                         int fd, uint32_t bytes) {
  (void)data;
  (void)f;
  const struct {
    uint32_t format, pad;
    uint64_t modifier;
  } *t = mmap(NULL, bytes, PROT_READ, MAP_PRIVATE, fd, 0);
  for (size_t i = 0; t != MAP_FAILED && i < bytes / sizeof(*t); i++)
    linear |= t[i].format == XRGB8888 && t[i].modifier == 0;
  if (ftruncate(fd, 0) == 0)
    fprintf(stderr, "a client can change everyone's formats\n"), exit(1);
  close(fd);
}
static void main_device(void *data, struct zwp_linux_dmabuf_feedback_v1 *f,
                        struct wl_array *device) {
  (void)data;
  (void)f;
  if (device->size == sizeof(gpu))
    memcpy(&gpu, device->data, sizeof(gpu));
}
static void feedback_done(void *data, struct zwp_linux_dmabuf_feedback_v1 *f) {
  (void)data;
  (void)f;
  done = true;
}
static void tranche(void *data, struct zwp_linux_dmabuf_feedback_v1 *f) {
  (void)data;
  (void)f;
}
static void tranche_array(void *data, struct zwp_linux_dmabuf_feedback_v1 *f,
                          struct wl_array *array) {
  (void)data;
  (void)f;
  (void)array;
}
static void tranche_flags(void *data, struct zwp_linux_dmabuf_feedback_v1 *f,
                          uint32_t flags) {
  (void)data;
  (void)f;
  (void)flags;
}
static const struct zwp_linux_dmabuf_feedback_v1_listener feedback_listener = {
    .done = feedback_done,
    .format_table = format_table,
    .main_device = main_device,
    .tranche_done = tranche,
    .tranche_target_device = tranche_array,
    .tranche_formats = tranche_array,
    .tranche_flags = tranche_flags};

static struct wl_buffer *as_dmabuf(int fd, size_t bytes, int width,
                                   int height) {
  const int device = open("/dev/udmabuf", O_RDWR | O_CLOEXEC);
  const struct udmabuf_create args = {
      .memfd = (uint32_t)fd, .flags = UDMABUF_FLAGS_CLOEXEC, .size = bytes};
  const int made = fcntl(fd, F_ADD_SEALS, F_SEAL_SHRINK) == 0
                       ? ioctl(device, UDMABUF_CREATE, &args)
                       : -1;
  if (made < 0) {
    perror("/dev/udmabuf");
    exit(1);
  }
  struct zwp_linux_buffer_params_v1 *params =
      zwp_linux_dmabuf_v1_create_params(dmabuf);
  zwp_linux_buffer_params_v1_add(params, made, 0, 0, (uint32_t)width * 4, 0, 0);
  return zwp_linux_buffer_params_v1_create_immed(
      params, width, height, getenv("ARGB") ? ARGB8888 : XRGB8888, 0);
}

static uint32_t *last_pixels;
static struct wl_buffer *buffer(int width, int height, uint32_t colour,
                                bool gpu_memory) {
  const size_t page = (size_t)sysconf(_SC_PAGESIZE);
  const size_t bytes =
      ((size_t)width * (size_t)height * 4 + page - 1) / page * page;
  const int fd = memfd_create("scaled", MFD_CLOEXEC | MFD_ALLOW_SEALING);
  uint32_t *pixels;
  if (fd < 0 || ftruncate(fd, (off_t)bytes) < 0 ||
      (pixels = mmap(NULL, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0)) ==
          MAP_FAILED) {
    perror("buffer");
    exit(1);
  }
  for (int y = 0; y < height; y++)
    for (int x = 0; x < width; x++)
      pixels[y * width + x] = colour ? colour : pattern(x, y);
  last_pixels = pixels;
  if (gpu_memory)
    return as_dmabuf(fd, bytes, width, height);
  struct wl_shm_pool *pool = wl_shm_create_pool(shm, fd, (int)bytes);
  return wl_shm_pool_create_buffer(pool, 0, width, height, width * 4,
                                   WL_SHM_FORMAT_XRGB8888);
}

static void settle(struct wl_display *display) {
  for (int i = 0; i < 20; i++) {
    if (wl_display_roundtrip(display) < 0) {
      fprintf(stderr, "the server ended us\n");
      exit(1);
    }
    usleep(10000);
  }
}

/* The kernel stamps each. What is sent here is 50 ms after the one before, plus
 * what its own time says. */
static void send_events(const char *path, const struct input_event *events,
                        size_t bytes) {
  static int64_t ms;
  struct input_event stamped[bytes / sizeof(*events)];
  for (size_t i = 0; i < bytes / sizeof(*events); i++) {
    const int64_t at = ms + events[i].input_event_usec / 1000;
    stamped[i] = events[i];
    stamped[i].input_event_sec = at / 1000;
    stamped[i].input_event_usec = at % 1000 * 1000;
  }
  ms += 50 + events[bytes / sizeof(*events) - 1].input_event_usec / 1000;
  const int fd = open(path, O_WRONLY | O_CLOEXEC);
  if (fd < 0 || write(fd, stamped, bytes) != (ssize_t)bytes)
    perror(path);
  close(fd);
}

/* One packet of the touchscreen's: finger number slot is at x, y, or lifted if
 * x is negative. More of them make one packet when only the last one ends it.
 */
static void finger_at(const char *path, int slot, int x, int y, bool ends) {
  const struct input_event events[] = {
      {.type = EV_ABS, .code = ABS_MT_SLOT, .value = slot},
      {.type = EV_ABS, .code = ABS_MT_TRACKING_ID, .value = x < 0 ? -1 : slot},
      {.type = EV_ABS, .code = ABS_MT_POSITION_X, .value = x < 0 ? 0 : x},
      {.type = EV_ABS, .code = ABS_MT_POSITION_Y, .value = x < 0 ? 0 : y},
      {.type = EV_SYN, .code = SYN_REPORT}};
  const size_t count = x < 0 ? 2 : 4;
  struct input_event packet[5];
  memcpy(packet, events, count * sizeof(events[0]));
  packet[count] = events[4];
  send_events(path, packet, (count + (ends ? 1 : 0)) * sizeof(events[0]));
}

/* All of them down at once, and up again at once. */
static void tap(const char *path, int fingers) {
  for (int i = 0; i < fingers; i++)
    finger_at(path, i, 300 + 100 * i, 800, i == fingers - 1);
  for (int i = 0; i < fingers; i++)
    finger_at(path, i, -1, 0, i == fingers - 1);
}

/* Two fingers of a hand in one packet, or with a third one between them. */
static void two_at(const char *path, int x1, int y1, int x2, int y2) {
  finger_at(path, 0, x1, y1, false);
  finger_at(path, 1, x2, y2, true);
}
static void row_at(const char *path, int fingers, int x, int y) {
  for (int i = 0; i < fingers; i++)
    finger_at(path, i, x < 0 ? -1 : x + 100 * i, y, i == fingers - 1);
}

/* The same on the real touchpad, in the panel's pixels: PAD in fake_panel.c. */
static void pad_at(const char *path, int slot, int x, int y, bool ends) {
  finger_at(path, slot, x < 0 ? -1 : 100 + 2 * x, 50 + 2 * y, ends);
}
static void pad_two(const char *path, int x1, int y1, int x2, int y2) {
  pad_at(path, 0, x1, y1, false);
  pad_at(path, 1, x2, y2, true);
}
/* A mouse to a place on the panel, from its corner, at 1.5 pixels a step. */
static void mouse_to(const char *path, double x, double y) {
  const struct input_event move[] = {
      {.type = EV_REL, .code = REL_X, .value = -20000},
      {.type = EV_REL, .code = REL_Y, .value = -20000},
      {.type = EV_SYN, .code = SYN_REPORT},
      {.type = EV_REL, .code = REL_X, .value = (int)(x / 1.5)},
      {.type = EV_REL, .code = REL_Y, .value = (int)(y / 1.5)},
      {.type = EV_SYN, .code = SYN_REPORT}};
  send_events(path, move, sizeof(move));
}
static void pad_button(const char *path, int down) {
  const struct input_event press[] = {
      {.type = EV_KEY, .code = BTN_LEFT, .value = down},
      {.type = EV_SYN, .code = SYN_REPORT}};
  send_events(path, press, sizeof(press));
}

/* A mouse's button that changes at these ms, down first, all read at once. The
 * mouse moves with each change. */
static void button_at(const char *path, int count, const int ms[]) {
  struct input_event events[24];
  for (int i = 0; i < count; i++) {
    const struct input_event one[] = {
        {.type = EV_REL, .code = REL_X, .value = i % 2 ? 2 : -2},
        {.type = EV_KEY, .code = BTN_LEFT, .value = !(i % 2)},
        {.type = EV_SYN, .code = SYN_REPORT}};
    memcpy(events + 3 * i, one, sizeof(one));
    for (int e = 3 * i; e < 3 * i + 3; e++)
      events[e].input_event_usec = ms[i] * 1000;
  }
  send_events(path, events, (size_t)count * 3 * sizeof(events[0]));
}

/* A pen's packet, in the glass's pixels from its very top: PEN in
 * fake_panel.c. */
static void pen_at(const char *path, int near, int tip, int x, int y) {
  const struct input_event packet[] = {
      {.type = EV_KEY, .code = BTN_TOOL_PEN, .value = near},
      {.type = EV_KEY, .code = BTN_TOUCH, .value = tip},
      {.type = EV_ABS, .code = ABS_X, .value = 100 + 2 * x},
      {.type = EV_ABS, .code = ABS_Y, .value = 50 + 2 * y},
      {.type = EV_SYN, .code = SYN_REPORT}};
  send_events(path, packet, sizeof(packet));
}
static void pen_key(const char *path, int code, int down) {
  const struct input_event packet[] = {
      {.type = EV_KEY, .code = (uint16_t)code, .value = down},
      {.type = EV_SYN, .code = SYN_REPORT}};
  send_events(path, packet, sizeof(packet));
}

/* The keys a wl_keyboard got, as pressed and released. */
static uint32_t keys_got[64];
static int keys_count;
static void keymap(void *data, struct wl_keyboard *keyboard, uint32_t format,
                   int fd, uint32_t size) {
  (void)data;
  (void)keyboard;
  (void)format;
  (void)size;
  close(fd);
}
static void key_enter(void *data, struct wl_keyboard *keyboard, uint32_t serial,
                      struct wl_surface *surface, struct wl_array *keys) {
  (void)data;
  (void)keyboard;
  (void)serial;
  (void)surface;
  (void)keys;
}
static void key_leave(void *data, struct wl_keyboard *keyboard, uint32_t serial,
                      struct wl_surface *surface) {
  (void)data;
  (void)keyboard;
  (void)serial;
  (void)surface;
}
static void key(void *data, struct wl_keyboard *keyboard, uint32_t serial,
                uint32_t time, uint32_t code, uint32_t state) {
  (void)data;
  (void)keyboard;
  (void)serial;
  (void)time;
  if (keys_count < 64)
    keys_got[keys_count++] = code * 2 + state; /* the code, and down or up */
}
static void modifiers(void *data, struct wl_keyboard *keyboard, uint32_t serial,
                      uint32_t depressed, uint32_t latched, uint32_t locked,
                      uint32_t group) {
  (void)data;
  (void)keyboard;
  (void)serial;
  (void)depressed;
  (void)latched;
  (void)locked;
  (void)group;
}
static void repeat_info(void *data, struct wl_keyboard *keyboard, int32_t rate,
                        int32_t delay) {
  (void)data;
  (void)keyboard;
  (void)rate;
  (void)delay;
}
static const struct wl_keyboard_listener keyboard_listener = {
    keymap, key_enter, key_leave, key, modifiers, repeat_info};

static void is_free(void *data, struct wl_buffer *which) {
  (void)which;
  *(bool *)data = true;
}
static const struct wl_buffer_listener buffer_listener = {is_free};

static bool told_to_draw;
static void draw_now(void *data, struct wl_callback *callback, uint32_t time) {
  (void)data;
  (void)time;
  wl_callback_destroy(callback);
  told_to_draw = true;
}
static const struct wl_callback_listener frame_listener = {draw_now};

/* A nested KWin draws nothing more until it has one of these two. */
static void sync_output(void *data, struct wp_presentation_feedback *feedback,
                        struct wl_output *output) {
  (void)data;
  (void)feedback;
  (void)output;
}
static void presented(void *data, struct wp_presentation_feedback *feedback,
                      uint32_t sec_hi, uint32_t sec_lo, uint32_t nsec,
                      uint32_t refresh, uint32_t seq_hi, uint32_t seq_lo,
                      uint32_t flags) {
  (void)data;
  (void)sec_hi;
  (void)sec_lo;
  (void)nsec;
  (void)seq_hi;
  (void)seq_lo;
  (void)flags;
  wp_presentation_feedback_destroy(feedback);
  told_refresh = refresh;
  answers++;
  shown_answers++;
}
static void discarded(void *data, struct wp_presentation_feedback *feedback) {
  (void)data;
  wp_presentation_feedback_destroy(feedback);
  answers++;
}
static const struct wp_presentation_feedback_listener when_listener = {
    sync_output, presented, discarded};
static void ask_when(struct wl_surface *surface) {
  wp_presentation_feedback_add_listener(
      wp_presentation_feedback(presentation, surface), &when_listener, NULL);
}

/* One finger down and up at x, y on the touchscreen, which is the glass. */
static void tap_at(const char *path, int x, int y) {
  finger_at(path, 0, x, y, true);
  finger_at(path, 0, -1, 0, true);
}

/* A tap as the Galaxy A13's touchscreen sends it: all 10 slots get a new
 * tracking id, and only the first one a pressure and a place. The others are
 * empty, and their 0s equal what the kernel last sent, so it drops them. */
#define A13_SLOTS 10
static void ghost_tap_at(const char *path, int x, int y) {
  static int id;
  struct input_event down[2 * A13_SLOTS + 4], up[2 * A13_SLOTS + 1];
  struct input_event *d = down, *u = up;
  for (int slot = 0; slot < A13_SLOTS; slot++) {
    *d++ = (struct input_event){
        .type = EV_ABS, .code = ABS_MT_SLOT, .value = slot};
    *d++ = (struct input_event){
        .type = EV_ABS, .code = ABS_MT_TRACKING_ID, .value = ++id};
    if (slot == 0) {
      *d++ = (struct input_event){
          .type = EV_ABS, .code = ABS_MT_PRESSURE, .value = 30};
      *d++ = (struct input_event){
          .type = EV_ABS, .code = ABS_MT_POSITION_X, .value = x};
      *d++ = (struct input_event){
          .type = EV_ABS, .code = ABS_MT_POSITION_Y, .value = y};
    }
    *u++ = (struct input_event){
        .type = EV_ABS, .code = ABS_MT_SLOT, .value = slot};
    *u++ = (struct input_event){
        .type = EV_ABS, .code = ABS_MT_TRACKING_ID, .value = -1};
  }
  *d++ = *u++ = (struct input_event){.type = EV_SYN, .code = SYN_REPORT};
  send_events(path, down, (size_t)(d - down) * sizeof(down[0]));
  send_events(path, up, (size_t)(u - up) * sizeof(up[0]));
}

static const uint8_t *panel_open(const char *path, int width, int height) {
  const size_t bytes = (size_t)(width + PAD) * (size_t)height * 4;
  const int image = open(path, O_RDONLY | O_CLOEXEC);
  const uint8_t *panel = mmap(NULL, bytes, PROT_READ, MAP_SHARED, image, 0);
  if (panel == MAP_FAILED) {
    perror(path);
    exit(1);
  }
  return panel;
}

static uint32_t panel_at(const uint8_t *panel, int width, int x, int y) {
  const uint8_t *p = panel + ((size_t)y * (size_t)(width + PAD) + x) * 4;
  return 0xff000000u | p[0] << 16 | p[1] << 8 | p[2];
}

static int failed;
/* The middle of a thing of the menu's, on a tab of the fake panel's menu. what:
 * on the monitor, or without: a monitor is there, or neither. */
enum screen { PHONE, PLUGGED, ON_MONITOR };
static void menu_thing(int width, int height, enum screen what, int tab,
                       int kind, int setting, int value, double *x, double *y) {
  const double u = menu_u(width, height);
  struct menu_view view = {.width = width,
                           .height = height,
                           .open = true,
                           .tab = tab,
                           .plugged = what != PHONE,
                           .on = what == ON_MONITOR,
                           .has_camera = true, /* the last row */
                           .note = ""};
  struct menu_item items[MENU_ITEMS];
  double side;
  menu_button_at(width, height, 0, MENU_RIGHT, MENU_PLACE, &side, &view.handle);
  const struct menu_item *item =
      menu_find(items, menu_page(&view, items), kind, setting, value);
  if (!item) {
    printf("FAILED: the menu has no %d, %d, %d\n", kind, setting, value);
    exit(1);
  }
  *x = (item->x + item->w / 2) * u;
  *y = (item->y + item->h / 2) * u;
}

/* Zygone's keyboard, opened from the menu with three taps. turn: the panel is
 * on its side, and glass_w is its width then. */
static void open_keyboard(struct wl_display *display, const char *touch,
                          int width, int height, int turn, int glass_w) {
  double at[3][2];
  menu_button_at(width, height, 0, MENU_RIGHT, MENU_PLACE, &at[0][0],
                 &at[0][1]);
  menu_thing(width, height, PHONE, TAB_SCREEN, ITEM_TAB, 0, TAB_INPUT,
             &at[1][0], &at[1][1]);
  menu_thing(width, height, PHONE, TAB_INPUT, ITEM_CHOICE, SET_KEYBOARD, 1,
             &at[2][0], &at[2][1]);
  for (int i = 0; i < 3; i++) {
    const int x = (int)at[i][0], y = (int)at[i][1];
    tap_at(touch, turn ? glass_w - 1 - y : x, turn ? x : y);
    settle(display);
  }
}

static void expect(const char *what, double got_x, double got_y, double x,
                   double y) {
  if (got_x == x && got_y == y)
    return;
  fprintf(stderr, "%s: got %g,%g, wanted %g,%g\n", what, got_x, got_y, x, y);
  failed = 1;
}

int main(int argc, char **argv) {
  if (argc < 7)
    return 2;
  const bool pad = argc > 7 && !strcmp(argv[7], "pad"),
             hwpad = argc > 7 && !strcmp(argv[7], "hwpad"),
             pen = argc > 7 && !strcmp(argv[7], "pen"),
             small = argc > 7 && !strcmp(argv[7], "small"),
             late = argc > 7 && !strcmp(argv[7], "late"),
             gone = argc > 7 && !strcmp(argv[7], "gone"),
             turned = argc > 8 && !strcmp(argv[7], "turned"),
             turning = argc > 7 && !strcmp(argv[7], "turning"),
             viewport = argc > 7 && !strcmp(argv[7], "viewport"),
             pixel = argc > 7 && !strcmp(argv[7], "pixel"),
             liar = argc > 7 && !strcmp(argv[7], "liar"),
             menu = argc > 7 && !strcmp(argv[7], "menu"),
             behind = argc > 7 && !strcmp(argv[7], "behind"),
             burst = argc > 7 && !strcmp(argv[7], "burst"),
             covered = argc > 7 && !strcmp(argv[7], "covered"),
             more = burst || covered || (argc > 7 && !strcmp(argv[7], "more")),
             ghost = argc > 7 && !strcmp(argv[7], "ghost"),
             moving = argc > 7 && !strcmp(argv[7], "move"),
             hidden = argc > 8 && !strcmp(argv[7], "hidden"),
             volume = argc > 7 && !strcmp(argv[7], "volume"),
             keyboard = argc > 7 && !strcmp(argv[7], "keyboard"),
             under = argc > 7 && !strcmp(argv[7], "under"),
             sharp = argc > 8 && !strcmp(argv[7], "sharp"),
             kwin = argc > 7 && !strcmp(argv[7], "kwin"),
             overlay = kwin && argc > 8 && !strcmp(argv[8], "overlay"),
             window = kwin && argc > 8 && !strcmp(argv[8], "window"),
             gpu_memory = argc > 7 && !pad && !hwpad && !pen && !small &&
                          !late && !gone && !turned && !turning && !viewport &&
                          !pixel && !liar && !menu && !more && !ghost &&
                          !moving && !hidden && !volume && !keyboard &&
                          !(sharp && argc < 10),
             direct = gpu_memory && !strcmp(argv[7], "direct"),
             four = gpu_memory && !strcmp(argv[7], "four");
  int width = atoi(argv[5]), height = atoi(argv[6]);
  /* turned: WIDTH and HEIGHT are the glass's, then TURN and ZOOM. The window
   * sees the glass turned, and ZOOM percent as large. */
  const int glass_w = width, glass_h = height,
            view_turn = (turned || pen) && argc > 8 ? atoi(argv[8]) : 0,
            zoom = (turned || pen) && argc > 9 ? atoi(argv[9])
                   : sharp                     ? atoi(argv[8])
                                               : 100;
  const int keys_turn = keyboard && argc > 8 ? atoi(argv[8]) : 0;
  if (keys_turn) {
    width = glass_h;
    height = glass_w;
  }
  if (turned || sharp || pen) {
    width = (view_turn % 180 ? glass_h : glass_w) * 100 / zoom;
    height = (view_turn % 180 ? glass_w : glass_h) * 100 / zoom;
  }
  struct wl_display *display = wl_display_connect(argv[1]);
  if (!display)
    return 1;
  struct wl_registry *registry = wl_display_get_registry(display);
  wl_registry_add_listener(registry, &registry_listener, NULL);
  wl_display_roundtrip(display);
  /* A desktop that restarts connects and shows its window seconds later. */
  if (late)
    usleep(1500000);

  if (gpu_memory) {
    zwp_linux_dmabuf_feedback_v1_add_listener(
        zwp_linux_dmabuf_v1_get_default_feedback(dmabuf), &feedback_listener,
        NULL);
    settle(display);
    if (!done || !linear || gpu != makedev(226, 128)) {
      fprintf(stderr, "no usable feedback\n");
      return 1;
    }
  }

  struct wl_surface *surface = wl_compositor_create_surface(compositor);
  struct xdg_surface *xdg = xdg_wm_base_get_xdg_surface(base, surface);
  xdg_surface_add_listener(xdg, &surface_listener, NULL);
  struct xdg_toplevel *toplevel = xdg_surface_get_toplevel(xdg);
  xdg_toplevel_add_listener(toplevel, &toplevel_listener, NULL);
  wl_surface_commit(surface);
  settle(display);
  expect("size before the scale", told_width, told_height, width, height);
  expect("what a window can be, before its size", told_can, 0, 1, 0);

  if (gone) {
    /* A desktop that leaves with its last picture just sent: the server finds
     * out while it draws that one, and what was on the panel stays. */
    wl_surface_attach(surface, buffer(width, height, 0xff102030, false), 0, 0);
    wl_surface_commit(surface);
    settle(display);
    wl_surface_attach(surface, buffer(width, height, 0xff102030, false), 0, 0);
    wl_surface_damage(surface, 0, 0, width, height);
    wl_callback_destroy(wl_surface_frame(surface));
    wl_surface_commit(surface);
    shutdown(wl_display_get_fd(display), SHUT_RD);
    wl_display_flush(display);
    usleep(300000);
    expect("the last picture stays, no black",
           panel_at(panel_open(argv[2], width, height), width, 500, 500) ==
               0xff102030u,
           0, 1, 0);
    return failed;
  }

  if (under) {
    /* Two windows while Zygone's keyboard is up, as a desktop with one drawn
     * by the CPU under one drawn by a GPU. The top one fills the space it was
     * told, above the keyboard, so nothing under it is seen, and its dma-buf
     * goes to the panel without a copy. */
    wl_surface_attach(surface, buffer(width, height, 0xff102030, false), 0, 0);
    wl_surface_commit(surface);
    settle(display);
    open_keyboard(display, argv[3], width, height, 0, width);
    const double u = menu_u(width, height);
    const int tall =
        (int)lround(osk_grid(width / u, width > height).height * u);
    for (int i = 0; i < 30 && told_height == height; i++)
      settle(display);
    expect("the window above the keyboard", told_width, told_height, width,
           height - tall);
    /* tall: it keeps its height, and what reaches under the keyboard shows
     * through it, so it has to be sent too. */
    if (!(argc > 8 && !strcmp(argv[8], "tall"))) {
      wl_surface_attach(surface,
                        buffer(width, height - tall, 0xff102030, false), 0, 0);
      wl_surface_damage(surface, 0, 0, width, height - tall);
      wl_surface_commit(surface);
    }
    struct wl_surface *top = wl_compositor_create_surface(compositor);
    struct xdg_surface *top_xdg = xdg_wm_base_get_xdg_surface(base, top);
    xdg_surface_add_listener(top_xdg, &surface_listener, NULL);
    static int top_told;
    xdg_toplevel_add_listener(xdg_surface_get_toplevel(top_xdg),
                              &toplevel_listener, &top_told);
    wl_surface_commit(top);
    settle(display);
    expect("the second window is told the same", told_width, told_height, width,
           height - tall);
    /* It takes that size: nothing makes the server tell it again. The one
     * under it hears it lose the keyboard's focus, which is its own. */
    const int told_before = top_told;
    for (int i = 0; i < 10; i++) {
      wl_surface_attach(top, buffer(width, height - tall, 0, true), 0, 0);
      wl_surface_damage(top, 0, 0, width, height - tall);
      wl_surface_commit(top);
      settle(display);
    }
    expect("the second window is not told its size again",
           top_told - told_before, 0, 0, 0);
    return failed;
  }
  if (kwin) {
    /* KWin 6.6+ (WaylandOutput::present, WaylandLayer::commit): the window is
     * a black single pixel stretched over it, and the picture, two dma-bufs it
     * flips, is on a subsurface. Premultiplied ARGB over black is its own
     * colour: one pixel at half alpha comes out as its colour on black. */
    if (!viewporter || !pixels || !subcompositor) {
      fprintf(stderr, "no viewporter, single pixels or subsurfaces\n");
      return 1;
    }
    const int w = told_width, h = told_height;
    wl_surface_attach(surface,
                      wp_single_pixel_buffer_manager_v1_create_u32_rgba_buffer(
                          pixels, 0, 0, 0, 0xffffffff),
                      0, 0);
    wp_viewport_set_destination(wp_viewporter_get_viewport(viewporter, surface),
                                w, h);
    struct wl_surface *picture = wl_compositor_create_surface(compositor);
    wl_subcompositor_get_subsurface(subcompositor, picture, surface);
    wp_viewport_set_destination(wp_viewporter_get_viewport(viewporter, picture),
                                w, h);
    bool back[2] = {true, true};
    struct wl_buffer *frames[2];
    uint32_t *memory[2];
    for (int i = 0; i < 2; i++) {
      frames[i] = buffer(w, h, 0, true);
      memory[i] = last_pixels;
      wl_buffer_add_listener(frames[i], &buffer_listener, &back[i]);
    }
    /* KWin 6.8 puts a client's window on its own subsurface above the picture
     * (seen on the S10 with glmark2, on the A16 after a turn). overlay: as the
     * A16's, all of the panel with a hole; window: as the S10's, a small one,
     * stretched twice its size and put off the corner. */
    struct wl_surface *top = NULL;
    const int top_w = window ? 40 : w, top_h = window ? 30 : h,
              top_x = window ? 13 : 0, top_y = window ? 21 : 0,
              stretch = window ? 2 : 1;
    if (overlay || window) {
      top = wl_compositor_create_surface(compositor);
      struct wl_subsurface *sub =
          wl_subcompositor_get_subsurface(subcompositor, top, surface);
      wl_subsurface_set_position(sub, top_x, top_y);
      wp_viewport_set_destination(wp_viewporter_get_viewport(viewporter, top),
                                  top_w * stretch, top_h * stretch);
      wl_surface_attach(top, buffer(top_w, top_h, 0, true), 0, 0);
      for (int i = 0; i < top_w * top_h; i++)
        last_pixels[i] = window ? 0x80202020u : 0;
      last_pixels[7 * top_w + 7] = 0x80404040u;
      last_pixels[9 * top_w + 9] = 0xff102030u;
      /* in the last part of a row */
      last_pixels[11 * top_w + top_w - 3] = 0x80404040u;
      wl_surface_damage(top, 0, 0, top_w, top_h);
      wl_surface_commit(top);
    }
    /* With something on top, once more after it is taken away. */
    for (int round = 0; round < (top ? 2 : 1); round++) {
      if (round == 1) {
        wl_surface_attach(top, NULL, 0, 0);
        wl_surface_commit(top);
      }
      for (turn = round * 20 + 1; turn <= round * 20 + 20; turn++) {
        const int next = turn % 2;
        for (int i = 0; i < 200 && !back[next]; i++) {
          wl_display_roundtrip(display);
          usleep(1000);
        }
        if (!back[next]) {
          fprintf(stderr, "picture %d never came back\n", turn);
          return 1;
        }
        back[next] = false;
        for (int y = 0; y < h; y++)
          for (int x = 0; x < w; x++)
            memory[next][y * w + x] = pattern(x, y);
        memory[next][5 * w + 5] = 0x80404040u;
        wl_surface_attach(picture, frames[next], 0, 0);
        wl_surface_damage(picture, 0, 0, w, h);
        wl_surface_commit(picture);
        wl_surface_damage(surface, 0, 0, w, h);
        wl_surface_commit(surface);
        wl_display_flush(display);
      }
      turn--;
      settle(display);
      if (getenv("DIRECT"))
        continue;
      /* The panel's own picture: copied, or the layers as Android would show
       * them. */
      const uint8_t *panel = panel_open(argv[2], width, height);
      int wrong = 0;
      for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
          uint32_t want = x == 5 && y == 5 ? 0xff404040u : pattern(x, y);
          const int tx = (x - top_x) / stretch, ty = (y - top_y) / stretch;
          if (round == 0 && top && x >= top_x && y >= top_y && tx < top_w &&
              ty < top_h) {
            const uint32_t p =
                tx == 9 && ty == 9 ? 0xff102030u
                : (tx == 7 && ty == 7) || (tx == top_w - 3 && ty == 11)
                    ? 0x80404040u
                : window ? 0x80202020u
                         : 0;
            want = p >> 24 == 255 ? p : over(p, want);
          }
          wrong += panel_at(panel, width, x, y) != want;
        }
      if (round == 0)
        expect("pixels off, with the half-alpha one as its colour on black",
               wrong, 0, 0, 0);
      else
        expect("pixels off after what was on top went", wrong, 0, 0, 0);
    }
    return failed;
  }

  if (turning) {
    /* The panel turns while the window is shown: it is told the new size, and
     * a finger afterwards lands turned. */
    wl_surface_attach(surface, buffer(width, height, 0, false), 0, 0);
    wl_surface_commit(surface);
    wl_touch_add_listener(wl_seat_get_touch(seat), &touch_listener, NULL);
    for (int i = 0; i < 30 && told_width != height; i++)
      settle(display);
    expect("the size told after the turn", told_width, told_height, height,
           width);
    expect("the output's name, once, and its new width", output_names,
           output_width, 1, height);
    wl_surface_attach(surface, buffer(height, width, 0, false), 0, 0);
    wl_surface_commit(surface);
    settle(display);
    const struct input_event at[] = {
        {.type = EV_ABS, .code = ABS_MT_SLOT, .value = 0},
        {.type = EV_ABS, .code = ABS_MT_TRACKING_ID, .value = 1},
        {.type = EV_ABS, .code = ABS_MT_POSITION_X, .value = 401},
        {.type = EV_ABS, .code = ABS_MT_POSITION_Y, .value = 601},
        {.type = EV_SYN, .code = SYN_REPORT}};
    send_events(argv[3], at, sizeof(at));
    settle(display);
    expect("a finger after the turn", touch_x, touch_y, 601, width - 401);
    return failed;
  }

  if (turned) {
    /* The panel is turned and zoomed by Zygone: the window is told that size,
     * and a finger on the touchscreen, which neither turns nor zooms, lands
     * turned and zoomed too. */
    wl_surface_attach(surface, buffer(width, height, 0, false), 0, 0);
    wl_surface_commit(surface);
    wl_touch_add_listener(wl_seat_get_touch(seat), &touch_listener, NULL);
    settle(display);
    const struct input_event at[] = {
        {.type = EV_ABS, .code = ABS_MT_SLOT, .value = 0},
        {.type = EV_ABS, .code = ABS_MT_TRACKING_ID, .value = 1},
        {.type = EV_ABS, .code = ABS_MT_POSITION_X, .value = 401},
        {.type = EV_ABS, .code = ABS_MT_POSITION_Y, .value = 601},
        {.type = EV_SYN, .code = SYN_REPORT}};
    send_events(argv[3], at, sizeof(at));
    settle(display);
    const double x = view_turn == 90    ? 601
                     : view_turn == 180 ? glass_w - 401
                     : view_turn == 270 ? glass_h - 601
                                        : 401;
    const double y = view_turn == 90    ? glass_w - 401
                     : view_turn == 180 ? glass_h - 601
                     : view_turn == 270 ? 401
                                        : 601;
    /* As Wayland carries it: in 256ths. */
    expect("a finger on a turned panel", touch_x, touch_y,
           wl_fixed_to_double(wl_fixed_from_double(x * 100 / zoom)),
           wl_fixed_to_double(wl_fixed_from_double(y * 100 / zoom)));
    return failed;
  }

  if (pen) {
    const char *touch = argv[3], *tip = argv[4];
    wl_surface_attach(surface, buffer(width, height, 0xff102030, false), 0, 0);
    wl_surface_commit(surface);
    wl_touch_add_listener(wl_seat_get_touch(seat), &touch_listener, NULL);
    settle(display);
    expect("a pen nobody uses is no mouse", seat_has & 1, 0, 0, 0);
    pen_at(tip, 1, 0, 10, 10);
    settle(display);
    expect("in range it is one", seat_has & 1, 0, 1, 0);
    if (!(seat_has & WL_SEAT_CAPABILITY_POINTER))
      return 1; /* asking for a pointer would end us */
    wl_pointer_add_listener(wl_seat_get_pointer(seat), &pointer_listener, NULL);
    pen_at(tip, 1, 0, 401, 601);
    settle(display);
    const int top = argc > 10 ? atoi(argv[10]) : 0, gy = 601 - top;
    const double x = view_turn == 90    ? gy
                     : view_turn == 180 ? glass_w - 401
                     : view_turn == 270 ? glass_h - gy
                                        : 401;
    const double y = view_turn == 90    ? glass_w - 401
                     : view_turn == 180 ? glass_h - gy
                     : view_turn == 270 ? 401
                                        : gy;
    expect("over the glass the mouse is where it is", mouse_x, mouse_y,
           wl_fixed_to_double(wl_fixed_from_double(x * 100 / zoom)),
           wl_fixed_to_double(wl_fixed_from_double(y * 100 / zoom)));
    expect("with no click", left_down + right_down + middle_down, 0, 0, 0);
    if (top) {
      pen_at(tip, 1, 1, 401, top / 2);
      const struct input_event slides[] = {
          {.type = EV_ABS, .code = ABS_Y, .value = 50 + 2 * 601},
          {.type = EV_SYN, .code = SYN_REPORT}};
      send_events(tip, slides, sizeof(slides));
      settle(display);
      expect("beside the camera the tip presses nothing, nor dragged off there",
             left_down, 0, 0, 0);
      pen_at(tip, 1, 0, 401, 601);
      pen_at(tip, 1, 1, 401, 601);
      settle(display);
      expect("the next press does", left_down, 0, 1, 0);
    }
    if (argc > 8)
      return failed;

    pen_at(tip, 1, 1, 500, 700);
    settle(display);
    expect("the tip on the glass presses", left_down, left_up, 1, 0);
    pen_at(tip, 1, 1, 520, 740);
    settle(display);
    expect("and drags", mouse_x, mouse_y, 520, 740);
    pen_at(tip, 1, 0, 520, 740);
    settle(display);
    expect("and lets go", left_down, left_up, 1, 1);
    pen_key(tip, BTN_STYLUS, 1);
    pen_key(tip, BTN_STYLUS2, 1);
    settle(display);
    expect("its buttons: right and middle", right_down, middle_down, 1, 1);
    pen_key(tip, BTN_STYLUS, 0);
    pen_key(tip, BTN_STYLUS2, 0);
    settle(display);
    expect("and up again", right_up, middle_up, 1, 1);
    pen_at(tip, 1, 1, 520, 740);
    pen_at(tip, 0, 0, 520, 740);
    settle(display);
    expect("lifted out of range at once: a click still", left_down, left_up, 2,
           2);
    pen_at(tip, 1, 1, 520, 740);
    pen_key(tip, BTN_TOOL_PEN, 0);
    settle(display);
    expect("gone without a word of its tip: let go", left_down, left_up, 3, 3);
    pen_at(tip, 0, 0, 520, 740);
    pen_at(tip, 1, 1, 520, 740);
    const struct input_event lost[] = {{.type = EV_SYN, .code = SYN_DROPPED},
                                       {.type = EV_SYN, .code = SYN_REPORT}};
    send_events(tip, lost, sizeof(lost));
    const struct input_event slides[] = {
        {.type = EV_ABS, .code = ABS_X, .value = 100 + 2 * 530},
        {.type = EV_SYN, .code = SYN_REPORT}};
    send_events(tip, slides, sizeof(slides));
    settle(display);
    expect("events that got lost let it go, until the next press", left_down,
           left_up, 4, 4);
    expect("and the mouse goes on with it", mouse_x, mouse_y, 530, 740);
    pen_at(tip, 0, 0, 530, 740);
    settle(display);

    /* The hand that holds it. */
    finger_at(touch, 0, 700, 900, true);
    settle(display);
    expect("a finger, with the pen away", touch_downs, touch_cancels, 1, 0);
    pen_at(tip, 1, 0, 520, 740);
    settle(display);
    expect("is taken back when the pen comes", touch_downs, touch_cancels, 1,
           1);
    finger_at(touch, 1, 720, 950, true);
    finger_at(touch, 1, -1, 0, true);
    settle(display);
    expect("and none is heard while it is there", touch_downs, touch_cancels, 1,
           1);
    pen_at(tip, 1, 0, 521, 740);
    finger_at(touch, 1, 720, 950, true);
    settle(display);
    pen_at(tip, 0, 0, 521, 740);
    settle(display);
    touch_x = -1;
    /* It moves: the kernel says no more of a finger that it told of before. */
    const struct input_event rests[] = {
        {.type = EV_ABS, .code = ABS_MT_SLOT, .value = 1},
        {.type = EV_ABS, .code = ABS_MT_POSITION_X, .value = 725},
        {.type = EV_SYN, .code = SYN_REPORT}};
    send_events(touch, rests, sizeof(rests));
    settle(display);
    expect("nor the one that still rests there after it", touch_downs, touch_x,
           1, -1);
    finger_at(touch, 1, -1, 0, false);
    finger_at(touch, 0, -1, 0, true);
    tap_at(touch, 700, 900);
    settle(display);
    expect("the next one is", touch_downs, touch_cancels, 2, 1);
    pen_at(tip, 1, 0, 520, 740);
    usleep(1200000);
    finger_at(touch, 0, 700, 900, true);
    settle(display);
    expect("a pen that says nothing more does not keep the touchscreen",
           touch_downs, touch_cancels, 3, 1);
    pen_at(tip, 1, 0, 522, 740);
    settle(display);
    expect("until it does", touch_downs, touch_cancels, 3, 2);
    finger_at(touch, 0, -1, 0, true);
    const struct input_event flips[] = {
        {.type = EV_KEY, .code = BTN_TOOL_PEN, .value = 0},
        {.type = EV_KEY, .code = BTN_TOOL_RUBBER, .value = 1},
        {.type = EV_KEY, .code = BTN_TOUCH, .value = 1},
        {.type = EV_SYN, .code = SYN_REPORT}};
    send_events(tip, flips, sizeof(flips));
    tap_at(touch, 700, 900);
    settle(display);
    expect("the eraser is a tip too", left_down, left_up, 5, 4);
    expect("and the hand is still not heard", touch_downs, touch_cancels, 3, 2);
    pen_key(tip, BTN_TOOL_RUBBER, 0);
    pen_at(tip, 0, 0, 522, 740);
    settle(display);

    /* Zygone's own menu and keyboard. */
    const uint8_t *panel = panel_open(argv[2], width, height);
    const double u = menu_u(width, height);
    double bx, by;
    menu_button_at(width, height, 0, MENU_RIGHT, MENU_PLACE, &bx, &by);
    const int beside_x = (int)(bx - 6 * u), page_x = width / 2,
              page_y = (int)(4 * u);
    finger_at(touch, 0, (int)bx, (int)by, true);
    pen_at(tip, 1, 0, 520, 740);
    settle(display);
    usleep((MENU_HOLD_MS + 200) * 1000);
    settle(display);
    expect("a finger held on the handle is taken back too: no grip",
           panel_at(panel, width, beside_x, (int)by), 0, 0xff102030u, 0);
    finger_at(touch, 0, -1, 0, true);
    pen_at(tip, 1, 1, (int)bx, (int)by);
    pen_at(tip, 1, 0, (int)bx, (int)by);
    settle(display);
    expect("the tip on the handle opens the menu",
           (panel_at(panel, width, page_x, page_y) & 0xf0f0f0) == 0, 0, 1, 0);
    pen_at(tip, 1, 0, page_x, (int)(500 * u));
    pen_key(tip, BTN_STYLUS2, 1);
    pen_at(tip, 1, 1, 80, 80);
    pen_at(tip, 0, 0, 80, 80);
    pen_key(tip, BTN_STYLUS2, 0);
    settle(display);
    expect("and on none of it closes it, going out of range at once",
           panel_at(panel, width, page_x, page_y), 0, 0xff102030u, 0);
    expect("the window heard no click of these", left_down, left_up, 5, 5);
    expect("nor of the side button on the menu", middle_down, middle_up, 1, 1);

    wl_keyboard_add_listener(wl_seat_get_keyboard(seat), &keyboard_listener,
                             NULL);
    open_keyboard(display, touch, width, height, 0, glass_w);
    for (int i = 0; i < 30 && told_height == height; i++)
      settle(display);
    const struct osk_grid g = osk_grid(width / u, false);
    double kx, kw;
    osk_slot(&g, OSK_TEN, 0, &kx, &kw);
    const int q_x = (int)((kx + kw / 2) * u),
              q_y = height - (int)lround(g.height * u) +
                    (int)((g.top[1] + g.tall[1] / 2) * u);
    keys_count = 0;
    pen_at(tip, 1, 1, q_x, q_y);
    settle(display);
    expect("the tip on a key", keys_count, keys_got[0], 1, KEY_Q * 2 + 1);
    pen_at(tip, 1, 1, q_x, q_y - 600);
    pen_at(tip, 1, 0, q_x, q_y - 600);
    settle(display);
    expect("which it stays on until it lifts", keys_count, keys_got[1], 2,
           KEY_Q * 2);
    expect("and the window heard no click of that", left_down, left_up, 5, 5);
    pen_key(tip, BTN_STYLUS2, 1);
    pen_at(tip, 1, 0, q_x, q_y);
    pen_key(tip, BTN_STYLUS2, 0);
    pen_key(tip, BTN_STYLUS2, 1);
    settle(display);
    expect("a side button is the window's above the keyboard, not on it",
           middle_down, middle_up, 2, 2);
    pen_key(tip, BTN_STYLUS2, 0);
    pen_at(tip, 0, 0, q_x, q_y);
    osk_slot(&g, OSK_BOTTOM, 2, &kx, &kw);
    finger_at(touch, 0, (int)((kx + kw / 2) * u),
              height - (int)lround(g.height * u) +
                  (int)((g.top[4] + g.tall[4] / 2) * u),
              true);
    settle(display);
    const int short_height = told_height;
    pen_at(tip, 1, 0, 520, 740);
    for (int i = 0; i < 3; i++)
      settle(display);
    expect("a palm on Hide does not hide it when the pen comes", told_height,
           short_height < height, short_height, 1);
    finger_at(touch, 0, -1, 0, true);
    pen_at(tip, 1, 1, 520, 740); /* down as we end: the server cleans up */
    settle(display);
    return failed;
  }

  if (small) {
    /* wlroots loses the first size and shows its own 1280x720. */
    told_width = told_height = 0;
    const int before = told_times;
    wl_surface_attach(surface, buffer(640, 360, 0, false), 0, 0);
    wl_surface_commit(surface);
    settle(display);
    expect("a window that comes too small is told the size again", told_width,
           told_height, width, height);
    expect("once", told_times - before, 0, 1, 0);
    wl_surface_attach(surface, buffer(width, height, 0xff204060, false), 0, 0);
    wl_surface_damage(surface, 0, 0, width, height);
    wl_surface_commit(surface);
    settle(display);
    expect("and not again when it has that size", told_times - before, 0, 1, 0);
    /* 250 lines higher, once it is committed. */
    xdg_surface_set_window_geometry(xdg, 0, 300, width, height - 400);
    settle(display);
    usleep(100000);
    settle(display);
    const uint8_t *seen = panel_open(argv[2], width, height);
    expect("a geometry with no commit after it moves nothing",
           panel_at(seen, width, width / 2, height - 1) == 0xff204060u, 0, 1,
           0);
    wl_surface_commit(surface);
    settle(display);
    usleep(100000);
    settle(display);
    expect("and with one it moves the window",
           panel_at(seen, width, width / 2, height - 1) == 0xff204060u, 0, 0,
           0);
    return failed;
  }

  if (sharp) {
    if (!viewporter || !fractional) {
      fprintf(stderr, "no wp_viewporter or no wp_fractional_scale_v1\n");
      return 1;
    }
    struct wp_fractional_scale_v1 *scale =
        wp_fractional_scale_manager_v1_get_fractional_scale(fractional,
                                                            surface);
    wp_fractional_scale_v1_add_listener(scale, &scale_listener, NULL);
    settle(display);
    expect("the scale told", told_scale, 0, (zoom > 100 ? zoom : 100) * 1.2, 0);
    const bool gpu = argc > 9;
    /* As the protocol says it: rounded, half away from zero. */
    const int w = (width * told_scale + 60) / 120,
              h = (height * told_scale + 60) / 120,
              iw = (int)lround(width * zoom / 100.0),
              ih = (int)lround(height * zoom / 100.0);
    const uint8_t *image = panel_open(argv[2], iw, ih);
    struct wp_viewport *view = wp_viewporter_get_viewport(viewporter, surface);
    wp_viewport_set_destination(view, width, height);
    /* Twice, in case the second one is drawn in another way. */
    for (turn = 0; turn < 2; turn++) {
      wl_surface_attach(surface, buffer(w, h, 0, gpu), 0, 0);
      wl_surface_damage(surface, 0, 0, width, height);
      wl_surface_commit(surface);
      settle(display);
      int wrong = 0;
      for (int y = 0; y < ih; y++)
        for (int x = 0; x < iw; x++)
          wrong += panel_at(image, iw, x, y) !=
                   pattern(x * (int64_t)w / iw, y * (int64_t)h / ih);
      expect("wrong pixels on the glass", wrong, 0, 0, 0);
    }
    /* Copied, only what is damaged is drawn again, all of it. A pixel or two
     * more may be: the panel's are larger than these. */
    if (!gpu) {
      const int x1 = w / 3 + 1, y1 = h / 4 + 1, x2 = x1 + 33, y2 = y1 + 47;
      struct wl_buffer *old = buffer(w, h, 0xff102030, false);
      wl_surface_attach(surface, old, 0, 0);
      wl_surface_damage_buffer(surface, 0, 0, INT32_MAX, INT32_MAX);
      wl_surface_commit(surface);
      settle(display);
      for (int i = 0; i < RING_SIZE; i++) { /* each of the panel's pictures */
        wl_surface_attach(surface, old, 0, 0);
        wl_surface_damage_buffer(surface, x1, y1, 1, 1);
        wl_surface_commit(surface);
        settle(display);
      }
      wl_surface_attach(surface, buffer(w, h, 0xff204060, false), 0, 0);
      wl_surface_damage_buffer(surface, x1, y1, x2 - x1, y2 - y1);
      wl_surface_commit(surface);
      settle(display);
      int stale = 0, more = 0;
      for (int y = 0; y < ih; y++)
        for (int x = 0; x < iw; x++) {
          const int sx = (int)(x * (int64_t)w / iw),
                    sy = (int)(y * (int64_t)h / ih);
          const bool fresh = panel_at(image, iw, x, y) == 0xff204060u;
          stale += !fresh && sx >= x1 && sx < x2 && sy >= y1 && sy < y2;
          more += fresh &&
                  (sx < x1 - 6 || sx >= x2 + 6 || sy < y1 - 6 || sy >= y2 + 6);
        }
      expect("damaged pixels left old, and others drawn", stale, more, 0, 0);
    }
    /* A small window at a place that is no whole pixel of the glass: its first
     * column, where it is drawn and not only where it is counted. */
    if (!gpu && zoom > 100) {
      struct wl_surface *top = wl_compositor_create_surface(compositor);
      struct wl_subsurface *sub =
          wl_subcompositor_get_subsurface(subcompositor, top, surface);
      wl_subsurface_set_desync(sub);
      wl_subsurface_set_position(sub, 1, 1);
      wl_surface_attach(top, buffer(100, 100, 0xff102030, false), 0, 0);
      wl_surface_commit(top);
      wl_surface_commit(surface);
      settle(display);
      struct wl_buffer *old = buffer(100, 100, 0xff102030, false);
      for (int i = 0; i <= RING_SIZE; i++) { /* the last one is the new one */
        wl_surface_attach(
            top, i < RING_SIZE ? old : buffer(100, 100, 0xff204060, false), 0,
            0);
        wl_surface_damage(top, 0, 0, 1, i < RING_SIZE ? 1 : 100);
        wl_surface_commit(top);
        settle(display);
      }
      const int x1 = (int)lround(zoom / 100.0),
                across = (int)lround(101 * zoom / 100.0) - x1;
      int stale = 0;
      for (int i = 0; i * 100 / across == 0; i++)
        stale += panel_at(image, iw, x1 + i, 50 * zoom / 100) != 0xff204060u;
      expect("columns of a small window left old", stale, 0, 0, 0);
      wl_subsurface_destroy(sub);
      wl_surface_destroy(top);
    }
    if (argc > 10) { /* the cursor, dense too, then the zoom goes: run.sh reads
                      * the sizes from the server's log */
      const struct input_event mouse[] = {
          {.type = EV_REL, .code = REL_X, .value = 10},
          {.type = EV_SYN, .code = SYN_REPORT}};
      send_events(argv[4], mouse, sizeof(mouse));
      settle(display);
      struct wl_surface *cursor = wl_compositor_create_surface(compositor);
      struct wp_viewport *small =
          wp_viewporter_get_viewport(viewporter, cursor);
      wl_pointer_set_cursor(wl_seat_get_pointer(seat), 0, cursor, 0, 0);
      for (int size = 400; size; size = size == 400 ? 24 : 0) {
        wp_viewport_set_destination(small, size, size);
        wl_surface_attach(
            cursor,
            buffer(size * zoom / 100, size * zoom / 100, 0xff654321, false), 0,
            0);
        wl_surface_commit(cursor);
        settle(display);
      }
      const int control = open(argv[10], O_WRONLY | O_CLOEXEC);
      if (control < 0 || write(control, "scale 100\n", 10) != 10)
        return 1;
      close(control);
      settle(display);
      wp_viewport_set_destination(view, iw, ih);
      wl_surface_attach(surface, buffer(iw, ih, 0, true), 0, 0);
      wl_surface_commit(surface);
      settle(display);
      return failed;
    }
    /* One that does not listen fills the panel still, and is stretched. */
    turn = 0;
    wp_fractional_scale_v1_destroy(scale);
    wp_viewport_destroy(view);
    wl_surface_attach(surface, buffer(width, height, 0, gpu), 0, 0);
    wl_surface_damage(surface, 0, 0, width, height);
    wl_surface_commit(surface);
    settle(display);
    int wrong = 0;
    for (int y = 0; y < ih; y++)
      for (int x = 0; x < iw; x++)
        wrong += panel_at(image, iw, x, y) !=
                 pattern(x * width / iw, y * height / ih);
    expect("wrong pixels, stretched by the panel", wrong, 0, 0, 0);
    return failed;
  }

  if (viewport) {
    if (!viewporter) {
      fprintf(stderr, "no wp_viewporter\n");
      return 1;
    }
    const bool gpu = argc > 8 && !strcmp(argv[8], "dmabuf");
    const uint8_t *panel = panel_open(argv[2], width, height);
    struct wp_viewport *view = wp_viewporter_get_viewport(viewporter, surface);
    if (gpu) {
      /* A destination that changes nothing: still shown without a copy. */
      wl_surface_attach(surface, buffer(width, height, 0, true), 0, 0);
      wp_viewport_set_destination(view, width, height);
      wl_surface_commit(surface);
      settle(display);
    }
    /* A quarter of the pixels, stretched over the panel. */
    wl_surface_attach(surface, buffer(width / 2, height / 2, 0, gpu), 0, 0);
    wp_viewport_set_destination(view, width, height);
    wl_surface_damage(surface, 0, 0, width, height);
    wl_surface_commit(surface);
    wl_touch_add_listener(wl_seat_get_touch(seat), &touch_listener, NULL);
    settle(display);
    int wrong = 0;
    for (int y = 0; y < height; y++)
      for (int x = 0; x < width; x++)
        wrong += panel_at(panel, width, x, y) != pattern(x / 2, y / 2);
    expect("wrong pixels, stretched", wrong, 0, 0, 0);
    const struct input_event at[] = {
        {.type = EV_ABS, .code = ABS_MT_SLOT, .value = 0},
        {.type = EV_ABS, .code = ABS_MT_TRACKING_ID, .value = 1},
        {.type = EV_ABS, .code = ABS_MT_POSITION_X, .value = 401},
        {.type = EV_ABS, .code = ABS_MT_POSITION_Y, .value = 601},
        {.type = EV_SYN, .code = SYN_REPORT}};
    send_events(argv[3], at, sizeof(at));
    settle(display);
    expect("a finger on a stretched window", touch_x, touch_y, 401, 601);
    /* The middle quarter of those. No damage: the new source is enough. */
    wp_viewport_set_source(
        view, wl_fixed_from_int(width / 4), wl_fixed_from_int(height / 4),
        wl_fixed_from_int(width / 4), wl_fixed_from_int(height / 4));
    wl_surface_commit(surface);
    settle(display);
    wrong = 0;
    for (int y = 0; y < height; y++)
      for (int x = 0; x < width; x++)
        wrong += panel_at(panel, width, x, y) !=
                 pattern(width / 4 + x / 4, height / 4 + y / 4);
    expect("wrong pixels, cropped", wrong, 0, 0, 0);
    /* Without it the window has its buffer's size, in the middle. */
    wp_viewport_destroy(view);
    wl_surface_commit(surface);
    settle(display);
    expect("the viewport gone: black around, the buffer in the middle",
           panel_at(panel, width, 0, 0) == 0xff000000u,
           panel_at(panel, width, width / 4, height / 4) == pattern(0, 0), 1,
           1);
    return failed;
  }

  if (volume) {
    /* The phone's own keys, while the guest is shown: a press and a release
     * of each for the window with the keyboard, on a phone with no keyboard of
     * its own. The fake panel taps Volume Up, Down and Power 1.5 seconds in. */
    wl_keyboard_add_listener(wl_seat_get_keyboard(seat), &keyboard_listener,
                             NULL);
    wl_surface_attach(surface, buffer(width, height, 0xff102030, false), 0, 0);
    wl_surface_commit(surface);
    const int taps = getuid() ? 6 : 4; /* root's desktop is not locked */
    for (int i = 0; i < 60 && keys_count < 6; i++) {
      usleep(50000);
      settle(display);
    }
    expect("taps heard", keys_count, 0, taps, 0);
    expect("Volume Up, down and up", keys_got[0], keys_got[1],
           KEY_VOLUMEUP * 2 + 1, KEY_VOLUMEUP * 2);
    expect("Volume Down, down and up", keys_got[2], keys_got[3],
           KEY_VOLUMEDOWN * 2 + 1, KEY_VOLUMEDOWN * 2);
    if (taps == 6)
      expect("Power, as the lock key", keys_got[4], keys_got[5],
             KEY_SCREENLOCK * 2 + 1, KEY_SCREENLOCK * 2);
    return failed;
  }

  if (keyboard) {
    /* Zygone's own keyboard, opened from the menu: the window is told
     * the space above it, and its keys reach the window as a keyboard's. Shift
     * and Ctrl once, a layer held for one symbol, Caps Lock on and off, then
     * Fn and Hide give the window its height back. Turned 90 when argv[8]
     * says so: the glass is then the panel on its side. */
    wl_keyboard_add_listener(wl_seat_get_keyboard(seat), &keyboard_listener,
                             NULL);
    wl_surface_attach(surface, buffer(width, height, 0xff102030, false), 0, 0);
    wl_surface_commit(surface);
    settle(display);
    open_keyboard(display, argv[3], width, height, keys_turn, glass_w);
    const double u = menu_u(width, height);
    const struct osk_grid g = osk_grid(width / u, width > height);
    const int tall = (int)lround(g.height * u);
    for (int i = 0; i < 30 && told_height == height; i++)
      settle(display);
    expect("the window above the keyboard", told_width, told_height, width,
           height - tall);
    /* It takes that size, and sits at the top: no black above it. */
    wl_surface_attach(surface, buffer(width, height - tall, 0xff204060, false),
                      0, 0);
    wl_surface_damage(surface, 0, 0, width, height - tall);
    wl_surface_commit(surface);
    settle(display);
    usleep(100000);
    settle(display);
    const uint8_t *seen = panel_open(argv[2], width, height);
    expect("the window's top and bottom lines, flush with the keyboard",
           panel_at(seen, width, width / 2, 0) == 0xff204060u,
           panel_at(seen, width, width / 2, height - tall - 1) == 0xff204060u,
           1, 1);
    /* A menu opened downwards from its bottom line: not under the keyboard. */
    struct xdg_positioner *place = xdg_wm_base_create_positioner(base);
    xdg_positioner_set_size(place, 100, 200);
    xdg_positioner_set_anchor_rect(place, 100, height - tall - 10, 10, 10);
    xdg_positioner_set_anchor(place, XDG_POSITIONER_ANCHOR_BOTTOM);
    xdg_positioner_set_gravity(place, XDG_POSITIONER_GRAVITY_BOTTOM);
    struct xdg_surface *menu = xdg_wm_base_get_xdg_surface(
        base, wl_compositor_create_surface(compositor));
    struct xdg_popup *popup = xdg_surface_get_popup(menu, xdg, place);
    xdg_popup_add_listener(popup, &popup_listener, NULL);
    settle(display);
    expect("a menu's bottom is above the keyboard", popup_bottom, 0,
           height - tall, 0);
    xdg_popup_destroy(popup);
    xdg_surface_destroy(menu);

    if (!keys_turn) { /* Caps Lock set on a keyboard plugged in stays on */
      double x, w;
      osk_slot(&g, OSK_SHIFT, 0, &x, &w);
      const struct input_event caps[] = {
          {.type = EV_KEY, .code = KEY_CAPSLOCK, .value = 1},
          {.type = EV_KEY, .code = KEY_CAPSLOCK, .value = 0},
          {.type = EV_SYN, .code = SYN_REPORT}};
      send_events(argv[4], caps, sizeof(caps));
      settle(display);
      for (int i = 0; i < 3; i++) { /* Shift: once, locked, off */
        tap_at(argv[3], (int)((x + w / 2) * u),
               height - tall + (int)((g.top[3] + g.tall[3] / 2) * u));
        settle(display);
      }
      expect("Caps Lock from elsewhere, and Shift locked here: off once",
             keys_count, keys_got[4], 6, KEY_CAPSLOCK * 2 + 1);
      keys_count = 0;
    }

    if (!keys_turn) { /* a key held while the touchscreen changes its ways */
      double x, w;
      osk_slot(&g, OSK_TEN, 0, &x, &w);
      finger_at(argv[3], 0, (int)((x + w / 2) * u),
                height - tall + (int)((g.top[1] + g.tall[1] / 2) * u), true);
      for (int i = 1; i < 5; i++)
        finger_at(argv[3], i, 200 + 100 * i, 800, i == 4);
      for (int i = 1; i < 5; i++)
        finger_at(argv[3], i, -1, 0, i == 4);
      settle(display);
      expect("q held, and four fingers tap: q is let go", keys_count,
             keys_got[1], 2, KEY_Q * 2);
      finger_at(argv[3], 0, -1, 0, true);
      usleep(400000);
      tap(argv[3], 4); /* back to plain touch */
      settle(display);

      /* A finger lifts and another lands in its slot, all in one packet: the
       * first one's key goes up, or it would repeat for ever. */
      const int qx = (int)((x + w / 2) * u), step = (int)(g.step * u),
                qy = height - tall + (int)((g.top[1] + g.tall[1] / 2) * u);
      keys_count = 0;
      finger_at(argv[3], 0, qx, qy, true);
      const struct input_event next[] = {
          {.type = EV_ABS, .code = ABS_MT_TRACKING_ID, .value = -1},
          {.type = EV_ABS, .code = ABS_MT_TRACKING_ID, .value = 77},
          {.type = EV_ABS, .code = ABS_MT_POSITION_X, .value = qx + step},
          {.type = EV_SYN, .code = SYN_REPORT}};
      send_events(argv[3], next, sizeof(next));
      finger_at(argv[3], 0, -1, 0, true);
      settle(display);
      expect("q, and w in its slot at once: q is let go", keys_count,
             keys_got[1], 4, KEY_Q * 2);

      /* The strip's left arrow is on every layer: held while ?123 is tapped,
       * it stays lit. The place looked at is beside its glyph. */
      double page_x, page_w;
      osk_slot(&g, OSK_TEN, 6, &x, &w);
      osk_slot(&g, OSK_BOTTOM, 0, &page_x, &page_w);
      const int arrow_x = (int)((x + w / 2) * u),
                arrow_y = height - tall + (int)((g.top[0] + 4) * u),
                page_y = height - tall + (int)((g.top[4] + g.tall[4] / 2) * u);
      uint32_t arrow[3];
      for (int i = 0; i < 3; i++) { /* held, on the other layer, let go */
        if (i == 0)
          finger_at(argv[3], 0, arrow_x, arrow_y, true);
        if (i == 1) {
          finger_at(argv[3], 1, (int)((page_x + page_w / 2) * u), page_y, true);
          finger_at(argv[3], 1, -1, 0, true);
        }
        if (i == 2)
          finger_at(argv[3], 0, -1, 0, true);
        usleep(100000);
        settle(display);
        arrow[i] = panel_at(panel_open(argv[2], width, height), width, arrow_x,
                            arrow_y);
      }
      expect("an arrow held across a layer: lit, still lit, and not",
             arrow[0] == 0xfff2f2f2u && arrow[1] == 0xfff2f2f2u,
             arrow[2] == 0xff262626u, 1, 1);
      finger_at(argv[3], 0, (int)((page_x + page_w / 2) * u), page_y, true);
      finger_at(argv[3], 0, -1, 0, true); /* ABC: letters again */
      settle(display);

      /* Ctrl locked, and a keyboard that missed something, or is gone, lets go
       * of all keys: Ctrl is off here too, so the next tap holds it again. */
      osk_slot(&g, OSK_TEN, 2, &x, &w);
      const int ctrl_x = (int)((x + w / 2) * u);
      const struct input_event dropped = {.type = EV_SYN, .code = SYN_DROPPED};
      keys_count = 0;
      for (int i = 0; i < 5; i++) {
        if (i == 2)
          send_events(argv[4], &dropped, sizeof(dropped));
        settle(display);
        tap_at(argv[3], ctrl_x, arrow_y);
        settle(display);
      }
      expect("Ctrl locked, let go of, and tapped: held again", keys_count,
             keys_got[2], 4, KEY_LEFTCTRL * 2 + 1);
      keys_count = 0;
    }

    /* Each: finger, row, its kind, slot, and whether this packet lifts it. */
    static const struct {
      int slot, row, kind, col;
      bool down, up;
    } presses[] = {
        {0, 1, OSK_TEN, 0, true, true},     /* q */
        {0, 3, OSK_SHIFT, 0, true, true},   /* Shift, once */
        {0, 2, OSK_STAGGER, 0, true, true}, /* a */
        {0, 4, OSK_BOTTOM, 0, true, true},  /* ?123 */
        {0, 1, OSK_TEN, 1, true, true},     /* 2 */
        {0, 4, OSK_BOTTOM, 0, true, true},  /* ABC */
        {0, 0, OSK_TEN, 2, true, true},     /* Ctrl, once */
        {0, 3, OSK_SHIFT, 3, true, true},   /* c */
        {0, 4, OSK_BOTTOM, 0, true, false}, /* ?123 held */
        {1, 2, OSK_TEN, 2, true, true},     /* $ with another finger */
        {0, 4, OSK_BOTTOM, 0, false, true}, /* ?123 let go: letters again */
        {0, 1, OSK_TEN, 0, true, true},     /* q */
        {0, 0, OSK_TEN, 5, true, true},     /* the strip's - */
        {0, 3, OSK_SHIFT, 0, true, true},   /* Shift, once */
        {0, 3, OSK_SHIFT, 0, true, true},   /* locked: Caps Lock */
        {0, 3, OSK_SHIFT, 0, true, true},   /* off */
        {0, 4, OSK_BOTTOM, 0, true, true},  /* ?123 */
        {0, 2, OSK_TEN, 3, true, false},    /* ~, and before it is up ... */
        {1, 4, OSK_BOTTOM, 5, true, true},  /* ... /, which is no ? */
        {0, 2, OSK_TEN, 3, false, true},    /* ~ let go */
        {0, 4, OSK_BOTTOM, 0, true, true},  /* ABC */
        {0, 1, OSK_TEN, 0, true, false},    /* q, and before it is up ... */
        {1, 3, OSK_SHIFT, 0, true, true},   /* ... Shift, once */
        {0, 1, OSK_TEN, 0, false, true},    /* q let go: Shift stays */
        {0, 3, OSK_SHIFT, 5, true, false},  /* b, which gets it, and ... */
        {1, 3, OSK_SHIFT, 3, true, true},   /* ... before it is up c, plain */
        {0, 3, OSK_SHIFT, 5, false, true},  /* b let go */
        {0, 4, OSK_BOTTOM, 1, true, true},  /* Fn */
        {0, 4, OSK_BOTTOM, 2, true, true},  /* Hide, beside Fn */
    };
    for (size_t i = 0; i < sizeof(presses) / sizeof(presses[0]); i++) {
      double x, w;
      osk_slot(&g, (enum osk_row)presses[i].kind, presses[i].col, &x, &w);
      const int px = (int)((x + w / 2) * u),
                py =
                    height - tall +
                    (int)((g.top[presses[i].row] + g.tall[presses[i].row] / 2) *
                          u);
      const int gx = keys_turn ? glass_w - 1 - py : px,
                gy = keys_turn ? px : py;
      if (presses[i].down)
        finger_at(argv[3], presses[i].slot, gx, gy, true);
      if (presses[i].up)
        finger_at(argv[3], presses[i].slot, -1, 0, true);
      usleep(20000);
      settle(display);
    }
    /* Each key's code, twice, and 1 if it went down. */
    static const uint32_t wanted[] = {KEY_Q * 2 + 1,
                                      KEY_Q * 2, /* q */
                                      KEY_LEFTSHIFT * 2 + 1,
                                      KEY_A * 2 + 1, /* Shift once, a */
                                      KEY_A * 2,
                                      KEY_LEFTSHIFT * 2, /* Shift let go */
                                      KEY_2 * 2 + 1,
                                      KEY_2 * 2, /* 2 */
                                      KEY_LEFTCTRL * 2 + 1,
                                      KEY_C * 2 + 1, /* Ctrl once, c */
                                      KEY_C * 2,
                                      KEY_LEFTCTRL * 2, /* Ctrl let go */
                                      KEY_LEFTSHIFT * 2 + 1,
                                      KEY_4 * 2 + 1, /* $ wraps a Shift */
                                      KEY_4 * 2,
                                      KEY_LEFTSHIFT * 2, /* around 4 */
                                      KEY_Q * 2 + 1,
                                      KEY_Q * 2, /* q */
                                      KEY_MINUS * 2 + 1,
                                      KEY_MINUS * 2, /* - */
                                      KEY_LEFTSHIFT * 2 + 1,
                                      KEY_LEFTSHIFT *
                                          2, /* Shift once, locked */
                                      KEY_CAPSLOCK * 2 + 1,
                                      KEY_CAPSLOCK * 2, /* is Caps Lock */
                                      KEY_CAPSLOCK * 2 + 1,
                                      KEY_CAPSLOCK * 2, /* off */
                                      KEY_LEFTSHIFT * 2 + 1,
                                      KEY_GRAVE * 2 + 1, /* ~ */
                                      KEY_LEFTSHIFT * 2,
                                      KEY_SLASH * 2 + 1,
                                      KEY_SLASH * 2, /* / under it */
                                      KEY_GRAVE * 2,
                                      KEY_Q * 2 + 1,
                                      KEY_LEFTSHIFT * 2 + 1,
                                      KEY_Q * 2,
                                      KEY_B * 2 + 1, /* q, then B */
                                      KEY_LEFTSHIFT * 2,
                                      KEY_C * 2 + 1,
                                      KEY_C * 2, /* and c */
                                      KEY_B * 2};
    const int count = (int)(sizeof(wanted) / sizeof(wanted[0]));
    for (int i = 0; i < 40 && keys_count < count; i++) {
      usleep(50000);
      settle(display);
    }
    expect("keys heard", keys_count, 0, count, 0);
    for (int i = 0; i < count && i < keys_count; i++)
      if (keys_got[i] != wanted[i]) {
        fprintf(stderr, "key %d: got %u %s, wanted %u %s\n", i, keys_got[i] / 2,
                keys_got[i] % 2 ? "down" : "up", wanted[i] / 2,
                wanted[i] % 2 ? "down" : "up");
        failed = 1;
      }
    for (int i = 0; i < 30 && told_height != height; i++)
      settle(display);
    expect("Hide keyboard: the window's height back", told_width, told_height,
           width, height);
    return failed;
  }

  if (hidden) {
    /* Back to Android without a takeover: the guest stays connected but gets
     * no frame and no touch until it is shown again. argv[8] is the fake
     * panel's pid, which hides and shows on SIGUSR2 as zygone's messages do. */
    const pid_t panel_pid = (pid_t)atoi(argv[8]);
    wl_surface_attach(surface, buffer(width, height, 0xff102030, false), 0, 0);
    wl_surface_commit(surface);
    wl_touch_add_listener(wl_seat_get_touch(seat), &touch_listener, NULL);
    settle(display);
    finger_at(argv[3], 0, 300, 300, true);
    settle(display);
    kill(panel_pid, SIGUSR2);
    settle(display);
    expect("a finger still down is taken back, not lifted: no tap",
           touch_cancels, touch_ups, 1, 0);
    told_to_draw = false;
    touch_x = -1;
    wl_callback_add_listener(wl_surface_frame(surface), &frame_listener, NULL);
    wl_surface_damage(surface, 0, 0, 1, 1);
    wl_surface_commit(surface);
    tap_at(argv[3], 300, 300);
    for (int i = 0; i < 5; i++) {
      usleep(100000);
      settle(display);
    }
    expect("hidden: no frame", told_to_draw, 0, 0, 0);
    expect("hidden: no touch", touch_x, 0, -1, 0);
    kill(panel_pid, SIGUSR2);
    for (int i = 0; i < 20 && !told_to_draw; i++)
      settle(display);
    expect("shown again: the frame", told_to_draw, 0, 1, 0);
    tap_at(argv[3], 300, 300);
    settle(display);
    expect("shown again: the touch", touch_x, 0, 300, 0);
    return failed;
  }

  if (ghost) {
    /* A touchscreen that opens every slot on each tap, and gives pressure to
     * the one finger there is (the Galaxy A13's). As on Android, a slot with
     * no pressure is no finger: the window gets one, and the menu's keys
     * work. */
    wl_surface_attach(surface, buffer(width, height, 0xff102030, false), 0, 0);
    wl_surface_commit(surface);
    wl_touch_add_listener(wl_seat_get_touch(seat), &touch_listener, NULL);
    settle(display);
    ghost_tap_at(argv[3], 300, 800);
    settle(display);
    expect("one finger for the window, where it was", touch_downs, touch_x, 1,
           300);
    const uint8_t *panel = panel_open(argv[2], width, height);
    double bx, by, x, y;
    menu_button_at(width, height, 0, MENU_RIGHT, MENU_PLACE, &bx, &by);
    ghost_tap_at(argv[3], (int)bx, (int)by);
    settle(display);
    expect("a tap on the handle: the menu",
           (panel_at(panel, width, width / 2, 8) & 0xf0f0f0) == 0, 0, 1, 0);
    menu_thing(width, height, PHONE, TAB_SCREEN, ITEM_MORE, SET_ZOOM, 0, &x,
               &y);
    ghost_tap_at(argv[3], (int)x, (int)y);
    for (int i = 0; i < 30 && told_width == width; i++)
      settle(display);
    expect("Zoom's plus: the size told", told_width, told_height,
           width * 100 / 125, height * 100 / 125);
    return failed;
  }

  if (menu) {
    /* Zygone's menu: the handle shows, a tap opens it over everything, Zoom's
     * plus zooms and lets the desktop be seen, a tap on that brings the page
     * back, the cross closes it. A finger held on the handle moves it to the
     * other side, a swipe in from it opens the menu before the finger lifts,
     * and the window hears none of it. Touches are on the glass, which is the
     * panel until the zoom. */
    wl_surface_attach(surface, buffer(width, height, 0xff102030, false), 0, 0);
    wl_surface_commit(surface);
    wl_touch_add_listener(wl_seat_get_touch(seat), &touch_listener, NULL);
    settle(display);
    touch_x = -1;
    /* run.sh's MONITOR=on */
    const enum screen on = argc > 8 ? ON_MONITOR : PHONE;
    const uint8_t *panel = panel_open(argv[2], width, height);
    double bx, by, x, y;
    menu_button_at(width, height, 0, MENU_RIGHT, MENU_PLACE, &bx, &by);
    expect("the handle: its light line",
           (panel_at(panel, width, (int)bx, (int)by) & 0xff) > 0xc0, 0, 1, 0);
    double u = menu_u(width, height);
    expect("and nothing beside it",
           panel_at(panel, width, (int)(width - 20 * u), (int)by), 0,
           0xff102030u, 0);
    tap_at(argv[3], (int)bx, (int)by);
    settle(display);
    const int probe = (int)(4 * u); /* down the middle: no thing is there */
    expect("a tap: the menu",
           (panel_at(panel, width, width / 2, probe) & 0xf0f0f0) == 0, 0, 1, 0);
    /* Read at once with a tap on the Rotation tab, as after a slow frame: it is
     * Zoom's plus still, and the page is Rotation's. */
    struct input_event both[12];
    for (int i = 0; i < 2; i++) {
      if (i)
        menu_thing(width, height, on, TAB_SCREEN, ITEM_TAB, 0, TAB_ROTATION, &x,
                   &y);
      else
        menu_thing(width, height, on, TAB_SCREEN, ITEM_MORE, SET_ZOOM, 0, &x,
                   &y);
      const struct input_event one[] = {
          {.type = EV_ABS, .code = ABS_MT_TRACKING_ID, .value = i},
          {.type = EV_ABS, .code = ABS_MT_POSITION_X, .value = (int)x},
          {.type = EV_ABS, .code = ABS_MT_POSITION_Y, .value = (int)y},
          {.type = EV_SYN, .code = SYN_REPORT},
          {.type = EV_ABS, .code = ABS_MT_TRACKING_ID, .value = -1},
          {.type = EV_SYN, .code = SYN_REPORT}};
      memcpy(both + 6 * i, one, sizeof(one));
    }
    send_events(argv[3], both, sizeof(both));
    for (int i = 0; i < 30 && told_width == width; i++)
      settle(display);
    const int zoomed_w = width * 100 / 125, zoomed_h = height * 100 / 125;
    expect("Zoom's plus: the size told, a step for one tap", told_width,
           told_height, zoomed_w, zoomed_h);
    panel = panel_open(argv[2], zoomed_w, zoomed_h);
    expect("the other tab's whole page",
           (panel_at(panel, zoomed_w, zoomed_w / 2, probe) & 0xf0f0f0) == 0, 0,
           1, 0);
    menu_thing(width, height, on, TAB_ROTATION, ITEM_TAB, 0, TAB_SCREEN, &x,
               &y);
    tap_at(argv[3], (int)x, (int)y);
    menu_thing(width, height, on, TAB_SCREEN, ITEM_NAME, SET_ZOOM, 0, &x, &y);
    tap_at(argv[3], (int)x, (int)y);
    settle(display);
    expect("a tap on a setting's name: the desktop, with only that over it",
           panel_at(panel, zoomed_w, zoomed_w / 2, probe),
           panel_at(panel, zoomed_w, (int)(20 * u / 1.25), (int)(y / 1.25)),
           0xff102030u, 0xff111111u);
    const double free_y = 500 * u; /* no thing is there on any page */
    tap_at(argv[3], width / 2, (int)free_y);
    settle(display);
    expect("a tap on the desktop: the page again, and not the note of how",
           (panel_at(panel, zoomed_w, zoomed_w / 2, probe) & 0xf0f0f0) == 0,
           panel_at(panel, zoomed_w, zoomed_w / 2, (int)(652 * u / 1.25)), 1,
           0xff000000u);
    menu_thing(width, height, on, TAB_SCREEN, ITEM_CLOSE, 0, 0, &x, &y);
    tap_at(argv[3], (int)x, (int)y);
    settle(display);
    expect("the cross closes it",
           panel_at(panel, zoomed_w, zoomed_w / 2, probe), 0, 0xff102030u, 0);
    /* The handle is where it was on the glass. Held still, then dragged to
     * the left half, a little lower. */
    finger_at(argv[3], 0, (int)bx, (int)by, true);
    settle(display);
    usleep((MENU_HOLD_MS + 300) * 1000);
    settle(display);
    finger_at(argv[3], 0, 300, (int)by + 68, true);
    settle(display);
    finger_at(argv[3], 0, -1, 0, true);
    settle(display);
    u = menu_u(zoomed_w, zoomed_h);
    double lx, ly;
    menu_button_at(zoomed_w, zoomed_h, 0, 0, 0, &lx, &ly);
    ly = (by + 68) / 1.25;
    expect("held and dragged: on the left",
           (panel_at(panel, zoomed_w, (int)lx, (int)ly) & 0xff) > 0xc0, 0, 1,
           0);
    expect("with no name beside it any more",
           panel_at(panel, zoomed_w, (int)(20 * u), (int)ly), 0, 0xff102030u,
           0);
    tap_at(argv[3], (int)(lx * 1.25), (int)(ly * 1.25));
    settle(display);
    const int probe_x = zoomed_w / 2, probe_y = (int)(4 * u);
    expect("a tap on it there: the menu",
           (panel_at(panel, zoomed_w, probe_x, probe_y) & 0xf0f0f0) == 0, 0, 1,
           0);
    tap_at(argv[3], width / 2, (int)free_y);
    settle(display);
    expect("a tap on none of it closes it",
           panel_at(panel, zoomed_w, probe_x, probe_y), 0, 0xff102030u, 0);
    finger_at(argv[3], 0, (int)(lx * 1.25), (int)(ly * 1.25), true);
    finger_at(argv[3], 0, (int)((lx + 30 * u) * 1.25), (int)(ly * 1.25), true);
    settle(display);
    expect("a swipe in: the menu, before the finger lifts",
           (panel_at(panel, zoomed_w, probe_x, probe_y) & 0xf0f0f0) == 0, 0, 1,
           0);
    finger_at(argv[3], 0, -1, 0, true);
    settle(display);
    expect("no touch reached the window", touch_x, 0, -1, 0);
    /* A mouse does all that a finger does there: a monitor has no other. */
    wl_pointer_add_listener(wl_seat_get_pointer(seat), &pointer_listener, NULL);
    menu_thing(zoomed_w, zoomed_h, on, TAB_SCREEN, ITEM_NAME, SET_ZOOM, 0, &x,
               &y);
    mouse_to(argv[4], x, y);
    pad_button(argv[4], 1);
    pad_button(argv[4], 0);
    mouse_to(argv[4], zoomed_w / 2, 500 * u);
    settle(display);
    expect("no cursor of Zygone's own over the desktop",
           panel_at(panel, zoomed_w, (int)(zoomed_w / 2 + 2 * u),
                    (int)(506 * u)) == 0xff102030u,
           0, 1, 0);
    mouse_leaves = 0;
    mouse_to(argv[4], x, y);
    settle(display);
    const int arrow_x = (int)(x + 2 * u), arrow_y = (int)(y + 6 * u);
    expect("on the setting there is one",
           panel_at(panel, zoomed_w, arrow_x, arrow_y) == 0xffffffffu, 0, 1, 0);
    const struct input_event more_of_it[] = {
        {.type = EV_KEY, .code = BTN_RIGHT, .value = 1},
        {.type = EV_KEY, .code = BTN_RIGHT, .value = 0},
        {.type = EV_REL, .code = REL_WHEEL, .value = 1},
        {.type = EV_SYN, .code = SYN_REPORT}};
    send_events(argv[4], more_of_it, sizeof(more_of_it));
    settle(display);
    expect("and the window hears no other button, and no wheel", right_down,
           wheel, 0, 0);
    mouse_to(argv[4], zoomed_w / 2, 500 * u);
    settle(display);
    expect("off it that one goes",
           panel_at(panel, zoomed_w, arrow_x, arrow_y) != 0xffffffffu, 0, 1, 0);
    const double was = mouse_x;
    for (int i = 0; i < 2; i++) { /* to the page, and out of that */
      pad_button(argv[4], 1);
      pad_button(argv[4], 0);
      settle(display);
    }
    expect("two clicks on none of it close it",
           panel_at(panel, zoomed_w, probe_x, probe_y), 0, 0xff102030u, 0);
    mouse_to(argv[4], lx, ly);
    settle(display);
    expect("the window hears of the mouse on the handle too, or its own cursor "
           "would stand still beside it",
           mouse_leaves, mouse_x < was - 50, 0, 1);
    pad_button(argv[4], 1);
    pad_button(argv[4], 0);
    settle(display);
    expect("a click on the handle: the menu",
           (panel_at(panel, zoomed_w, probe_x, probe_y) & 0xf0f0f0) == 0, 0, 1,
           0);
    expect("the window heard no click of these", left_down, left_up, 0, 0);
    mouse_to(argv[4], zoomed_w / 2, 500 * u);
    for (int i = 0; i < 2; i++) { /* one closes it, one is the window's */
      pad_button(argv[4], 1);
      pad_button(argv[4], 0);
      settle(display);
    }
    expect("and the next one is the window's", left_down, left_up, 1, 1);

    /* A worn button bounces: one click came as two, which opened the menu and
     * closed it. */
    button_at(argv[4], 8, (const int[]){0, 4, 8, 90, 94, 98, 114, 118});
    settle(display);
    expect("a click that bounces is one", left_down, left_up, 2, 2);
    button_at(argv[4], 4, (const int[]){0, 40, 80, 120});
    settle(display);
    expect("a fast double click is two", left_down, left_up, 4, 4);
    button_at(argv[4], 4, (const int[]){0, 200, 205, 400});
    settle(display);
    expect("a button that lets go while it is held, once", left_down, left_up,
           6, 6);
    button_at(argv[4], 4, (const int[]){0, 200, 205, 400});
    settle(display);
    expect("is known from then on", left_down, left_up, 7, 7);
    button_at(argv[4], 4, (const int[]){0, 40, 80, 120});
    settle(display);
    expect("and its double click is still two", left_down, left_up, 9, 9);
    mouse_to(argv[4], lx, ly);
    button_at(argv[4], 4, (const int[]){0, 90, 94, 98});
    settle(display);
    expect("a click that bounces on the handle: the menu stays",
           (panel_at(panel, zoomed_w, probe_x, probe_y) & 0xf0f0f0) == 0, 0, 1,
           0);
    return failed;
  }

  if (behind) {
    /* The touchscreen as a touchpad: the mouse it moves passes behind Zygone's
     * handle and menu, and a finger is what those hear. Then a real mouse
     * beside it, which uses them. */
    wl_surface_attach(surface, buffer(width, height, 0xff102030, false), 0, 0);
    wl_surface_commit(surface);
    wl_pointer_add_listener(wl_seat_get_pointer(seat), &pointer_listener, NULL);
    settle(display);
    const uint8_t *panel = panel_open(argv[2], width, height);
    const double u = menu_u(width, height);
    double bx, by;
    menu_button_at(width, height, 0, MENU_RIGHT, MENU_PLACE, &bx, &by);
    const int page_x = width / 2, page_y = (int)(4 * u), on_x = (int)(100 * u),
              on_y = (int)(500 * u), arrow_x = (int)(102 * u),
              arrow_y = (int)(506 * u);
    /* From the middle, at 1.5 pixels a step. */
    finger_at(argv[3], 0, 200, 600, true);
    finger_at(argv[3], 0, 200 + (int)((bx - width / 2) / 1.5),
              600 + (int)((by - height / 2) / 1.5), true);
    finger_at(argv[3], 0, -1, 0, true);
    usleep(400000);
    tap(argv[3], 1);
    usleep(300000);
    settle(display);
    expect("a click where the handle is: the window's", left_down, left_up, 1,
           1);
    expect("and no menu", panel_at(panel, width, page_x, page_y), 0,
           0xff102030u, 0);
    const double was = mouse_y;
    usleep(400000);
    finger_at(argv[3], 0, 400, 1200, true);
    finger_at(argv[3], 0, 400, 1000, true);
    finger_at(argv[3], 0, -1, 0, true);
    usleep(400000);
    settle(display);
    expect("the mouse goes on after it", mouse_y < was - 50, 0, 1, 0);
    mouse_leaves = 0;
    tap_at(argv[3], (int)bx, (int)by);
    settle(display);
    expect("a finger on the handle: the menu",
           (panel_at(panel, width, page_x, page_y) & 0xf0f0f0) == 0, 0, 1, 0);
    expect("which the window's mouse has nothing to do with", mouse_leaves,
           left_down, 0, 1);

    mouse_to(argv[4], on_x, on_y);
    settle(display);
    expect("a mouse on that: Zygone's own cursor",
           panel_at(panel, width, arrow_x, arrow_y), 0, 0xffffffffu, 0);
    tap_at(argv[3], width - 80, 80); /* beside it: closed, and no click */
    usleep(400000);
    settle(display);
    expect("a finger closes it, and that cursor goes with it",
           panel_at(panel, width, page_x, page_y),
           panel_at(panel, width, arrow_x, arrow_y), 0xff102030u, 0xff102030u);
    mouse_to(argv[4], bx, by);
    pad_button(argv[4], 1);
    pad_button(argv[4], 0);
    mouse_to(argv[4], on_x, on_y);
    settle(display);
    expect(
        "a mouse's click on the handle: the menu, and its cursor moves on it",
        (panel_at(panel, width, page_x, page_y) & 0xf0f0f0) == 0,
        panel_at(panel, width, arrow_x, arrow_y), 1, 0xffffffffu);
    mouse_to(argv[4], width - 60, 60);
    pad_button(argv[4], 1);
    pad_button(argv[4], 0);
    settle(display);
    expect("one beside it closes it", panel_at(panel, width, page_x, page_y), 0,
           0xff102030u, 0);
    mouse_to(argv[4], bx, by);
    finger_at(argv[3], 0, 400, 1000, true);
    finger_at(argv[3], 0, 400, 1040, true);
    finger_at(argv[3], 0, 400, 1000, true);
    finger_at(argv[3], 0, -1, 0, true);
    usleep(400000);
    tap(argv[3], 1);
    usleep(300000);
    settle(display);
    expect("moved by the touchscreen again, a click there is the window's",
           left_down, left_up, 2, 2);
    expect("and no menu again", panel_at(panel, width, page_x, page_y), 0,
           0xff102030u, 0);

    /* And a plugged-in touchpad, which has no part in that. */
    const struct input_event presses = {
        .type = EV_ABS, .code = ABS_MT_PRESSURE, .value = 50};
    send_events(argv[8], &presses, sizeof(presses));
    pad_at(argv[8], 0, 400, 600, true);
    pad_at(argv[8], 0, -1, 0, true);
    usleep(400000);
    settle(display);
    expect("a real touchpad's tap there: the menu",
           (panel_at(panel, width, page_x, page_y) & 0xf0f0f0) == 0, left_down,
           1, 2);
    tap_at(argv[3], width - 80, 80);
    settle(display);

    wl_keyboard_add_listener(wl_seat_get_keyboard(seat), &keyboard_listener,
                             NULL);
    /* The mouse that the touchscreen moves, low down, when the keyboard comes:
     * it cannot type there, and was left standing on the keys. */
    for (int i = 0; i < 2; i++) {
      finger_at(argv[3], 0, 400, 200, true);
      finger_at(argv[3], 0, 400, 1400, true);
      finger_at(argv[3], 0, -1, 0, true);
      usleep(400000);
    }
    settle(display);
    expect("the mouse at the bottom", mouse_y, 0, height - 1, 0);
    open_keyboard(display, argv[3], width, height, 0, width);
    for (int i = 0; i < 30 && told_height == height; i++)
      settle(display);
    /* The window did not take its new size, so its middle is shown. */
    const double last = told_height - 1 + (height - told_height) / 2;
    expect("the keyboard comes: it is at the last line above it", mouse_y, 0,
           last, 0);
    finger_at(argv[3], 0, 400, 1000, true);
    finger_at(argv[3], 0, 400, 1200, true);
    finger_at(argv[3], 0, 400, 1100, true);
    finger_at(argv[3], 0, -1, 0, true);
    usleep(400000);
    settle(display);
    expect("and goes up from there at once", mouse_y < last - 50, 0, 1, 0);
    const struct osk_grid g = osk_grid(width / u, false);
    double kx, kw;
    osk_slot(&g, OSK_TEN, 0, &kx, &kw);
    keys_count = 0;
    mouse_to(argv[4], (kx + kw / 2) * u,
             height - g.height * u + (g.top[1] + g.tall[1] / 2) * u);
    pad_button(argv[4], 1);
    pad_button(argv[4], 0);
    settle(display);
    expect("a mouse's click on a key of Zygone's keyboard types it", keys_count,
           left_down, 2, 2);
    return failed;
  }

  if (moving) {
    /* With a monitor plugged in the menu has a row that sends the desktop
     * there, by a finger. There a mouse opens Zygone's keyboard, types on it
     * and hides it, and brings the desktop back: run.sh reads both moves in the
     * log. The menu there has fewer rows. */
    wl_surface_attach(surface, buffer(width, height, 0xff102030, false), 0, 0);
    wl_surface_commit(surface);
    settle(display);
    const double u = menu_u(width, height);
    double at[3][2];
    wl_keyboard_add_listener(wl_seat_get_keyboard(seat), &keyboard_listener,
                             NULL);
    wl_pointer_add_listener(wl_seat_get_pointer(seat), &pointer_listener, NULL);
    for (int i = 0; i < 3; i++) {
      const enum screen on = i ? ON_MONITOR : PLUGGED;
      const int tab = i == 1 ? TAB_INPUT : TAB_SCREEN;
      menu_button_at(width, height, 0, MENU_RIGHT, MENU_PLACE, &at[0][0],
                     &at[0][1]);
      menu_thing(width, height, on, tab, ITEM_TAB, 0, tab, &at[1][0],
                 &at[1][1]);
      if (i == 1)
        menu_thing(width, height, on, tab, ITEM_CHOICE, SET_KEYBOARD, 1,
                   &at[2][0], &at[2][1]);
      else
        menu_thing(width, height, on, tab, ITEM_BUTTON, SET_MOVE, i > 0,
                   &at[2][0], &at[2][1]);
      for (int j = 0; j < 3; j++) {
        if (i) {
          mouse_to(argv[4], at[j][0], at[j][1]);
          pad_button(argv[4], 1);
          pad_button(argv[4], 0);
        } else {
          tap_at(argv[3], (int)at[j][0], (int)at[j][1]);
        }
        settle(display);
      }
      if (i != 1)
        continue;
      const struct osk_grid g = osk_grid(width / u, false);
      const double top = height - g.height * u;
      double x, w;
      for (int j = 0; j < 30 && told_height == height; j++)
        settle(display);
      keys_count = 0;
      osk_slot(&g, OSK_TEN, 0, &x, &w);
      mouse_to(argv[4], (x + w / 2) * u, top + (g.top[1] + g.tall[1] / 2) * u);
      settle(display);
      /* The window did not take its new size, so its middle is shown. */
      expect("on a key the window's mouse is at its last line", mouse_y,
             mouse_leaves, told_height - 1 + (height - told_height) / 2, 0);
      pad_button(argv[4], 1);
      settle(display);
      expect("a click on a key", keys_count, keys_got[0], 1, KEY_Q * 2 + 1);
      pad_button(argv[4], 0);
      settle(display);
      expect("until it is let go", keys_count, keys_got[1], 2, KEY_Q * 2);
      osk_slot(&g, OSK_BOTTOM, 2, &x, &w);
      mouse_to(argv[4], (x + w / 2) * u, top + (g.top[4] + g.tall[4] / 2) * u);
      pad_button(argv[4], 1);
      pad_button(argv[4], 0);
      for (int j = 0; j < 30 && told_height != height; j++)
        settle(display);
      expect("a click on Hide", told_height, 0, height, 0);
    }
    expect("the cursor of Zygone's own did not come along",
           panel_at(panel_open(argv[2], width, height), width,
                    (int)(at[2][0] + 2 * u), (int)(at[2][1] + 6 * u)),
           0, 0xff102030u, 0);
    return failed;
  }

  if (more) {
    /* The menu on a phone whose camera takes the TOP lines above the glass:
     * Back to Android, and "Use the camera area" gives the window those lines.
     * Touches are on the touchscreen, which covers the camera's lines too. */
    const int top = atoi(argv[8]);
    wl_surface_attach(surface, buffer(width, height, 0xff102030, false), 0, 0);
    wl_surface_commit(surface);
    settle(display);
    double bx, by, x, y;
    menu_button_at(width, height, 0, MENU_RIGHT, MENU_PLACE, &bx, &by);
    tap_at(argv[3], (int)bx, (int)by + top);
    settle(display);
    if (covered) {
      /* A window that draws whenever it is told to, under the page that covers
       * it: it is told each time, and its last picture is there when the page
       * goes, though it draws no more (run.sh counts the copies). */
      struct wl_buffer *const two[] = {
          buffer(width, height, 0xff405060, false),
          buffer(width, height, 0xff708090, false)};
      int told = 0;
      for (int i = 0; i < 60; i++) {
        told_to_draw = false;
        wl_callback_add_listener(wl_surface_frame(surface), &frame_listener,
                                 NULL);
        wl_surface_attach(surface, two[i % 2], 0, 0);
        wl_surface_damage(surface, 0, 0, width, height);
        wl_surface_commit(surface);
        for (int k = 0; k < 50 && !told_to_draw; k++) {
          wl_display_roundtrip(display);
          usleep(2000);
        }
        told += told_to_draw;
      }
      expect("told to draw under the page", told, 0, 60, 0);
      menu_thing(width, height, PHONE, TAB_SCREEN, ITEM_CLOSE, 0, 0, &x, &y);
      tap_at(argv[3], (int)x, (int)y + top);
      settle(display);
      expect("the last picture, when the page is gone",
             panel_at(panel_open(argv[2], width, height), width, width / 2,
                      height / 2),
             0, 0xff708090u, 0);
      return failed;
    }
    if (burst) {
      /* A tap on Brightness's plus that slides 40 times before it lifts, and
       * another one, all read at once as a phone reads a backlog. Both count,
       * and it is drawn a few times, not 40 (run.sh counts). */
      struct input_event all[2 * (4 + 41 * 2)];
      size_t n = 0;
      menu_thing(width, height, PHONE, TAB_SCREEN, ITEM_MORE, SET_BRIGHTNESS, 0,
                 &x, &y);
      for (int tap = 0; tap < 2; tap++) {
        all[n++] = (struct input_event){
            .type = EV_ABS, .code = ABS_MT_TRACKING_ID, .value = tap};
        all[n++] = (struct input_event){
            .type = EV_ABS, .code = ABS_MT_POSITION_X, .value = (int)x};
        for (int i = 0; i <= 40; i++) {
          all[n++] = (struct input_event){.type = EV_ABS,
                                          .code = ABS_MT_POSITION_Y,
                                          .value = (int)y + top + i * 4};
          all[n++] = (struct input_event){.type = EV_SYN, .code = SYN_REPORT};
        }
        all[n++] = (struct input_event){
            .type = EV_ABS, .code = ABS_MT_TRACKING_ID, .value = -1};
        all[n++] = (struct input_event){.type = EV_SYN, .code = SYN_REPORT};
      }
      send_events(argv[3], all, n * sizeof(all[0]));
      settle(display);
      return failed;
    }
    menu_thing(width, height, PHONE, TAB_SCREEN, ITEM_TAB, 0, TAB_ANDROID, &x,
               &y);
    tap_at(argv[3], (int)x, (int)y + top);
    menu_thing(width, height, PHONE, TAB_ANDROID, ITEM_BUTTON, SET_LEAVE, 0, &x,
               &y);
    tap_at(argv[3], (int)x, (int)y + top);
    settle(display);
    tap_at(argv[3], (int)bx, (int)by + top);
    menu_thing(width, height, PHONE, TAB_ANDROID, ITEM_TAB, 0, TAB_SCREEN, &x,
               &y);
    tap_at(argv[3], (int)x, (int)y + top);
    menu_thing(width, height, PHONE, TAB_SCREEN, ITEM_SWITCH, SET_CAMERA, 0, &x,
               &y);
    tap_at(argv[3], (int)x, (int)y + top);
    for (int i = 0; i < 30 && told_height == height; i++)
      settle(display);
    expect("Use the camera area: the size told", told_width, told_height, width,
           height + top);
    return failed;
  }

  if (liar) {
    /* A nested KWin 6.3.6 that was turned in its own settings sends damage
     * measured on itself turned: it reaches outside the window and leaves
     * part of it out. All of the new picture has to show anyway. */
    struct wl_buffer *old = buffer(width, height, 0xff102030, false);
    wl_surface_attach(surface, old, 0, 0);
    wl_surface_damage(surface, 0, 0, width, height);
    wl_surface_commit(surface);
    settle(display);
    /* Till each of the panel's pictures has been drawn whole once: after
     * that only damage is drawn. */
    for (int i = 0; i < RING_SIZE; i++) {
      wl_surface_attach(surface, old, 0, 0);
      wl_surface_damage(surface, 0, 0, 1, 1);
      wl_surface_commit(surface);
      settle(display);
    }
    wl_surface_attach(surface, buffer(width, height, 0xff204060, false), 0, 0);
    wl_surface_damage(surface, 0, 0, height, width);
    wl_surface_commit(surface);
    settle(display);
    const uint8_t *panel = panel_open(argv[2], width, height);
    int wrong = 0;
    for (int y = 0; y < height; y++)
      for (int x = 0; x < width; x++)
        wrong += panel_at(panel, width, x, y) != 0xff204060u;
    expect("old pixels left", wrong, 0, 0, 0);
    return failed;
  }

  if (pixel) {
    if (!viewporter || !pixels) {
      fprintf(stderr, "no wp_single_pixel_buffer_manager_v1\n");
      return 1;
    }
    /* 0xXXXXXXXX is 0xXX of 0xff exactly. */
    wl_surface_attach(
        surface,
        wp_single_pixel_buffer_manager_v1_create_u32_rgba_buffer(
            pixels, 0x20202020, 0x40404040, 0x60606060, 0xffffffff),
        0, 0);
    wp_viewport_set_destination(wp_viewporter_get_viewport(viewporter, surface),
                                width, height);
    /* Black at half, premultiplied, over 50x30 of it. */
    struct wl_surface *child = wl_compositor_create_surface(compositor);
    wl_subsurface_set_position(
        wl_subcompositor_get_subsurface(subcompositor, child, surface), 100,
        100);
    wl_surface_attach(child,
                      wp_single_pixel_buffer_manager_v1_create_u32_rgba_buffer(
                          pixels, 0, 0, 0, 0x80808080),
                      0, 0);
    wp_viewport_set_destination(wp_viewporter_get_viewport(viewporter, child),
                                50, 30);
    wl_surface_commit(child);
    wl_surface_commit(surface);
    settle(display);
    const uint8_t *panel = panel_open(argv[2], width, height);
    int wrong = 0;
    for (int y = 0; y < height; y++)
      for (int x = 0; x < width; x++) {
        const bool under = x >= 100 && x < 150 && y >= 100 && y < 130;
        wrong +=
            panel_at(panel, width, x, y) != (under ? 0xff102030u : 0xff204060u);
      }
    expect("wrong pixels", wrong, 0, 0, 0);
    return failed;
  }

  wl_surface_set_buffer_scale(surface, SCALE);
  bool is_back[2] = {false, true};
  struct wl_buffer *pictures[2] = {buffer(width, height, 0, gpu_memory)};
  uint32_t *memory[2] = {last_pixels};
  wl_buffer_add_listener(pictures[0], &buffer_listener, &is_back[0]);
  wl_surface_attach(surface, pictures[0], 0, 0);
  wl_surface_damage(surface, 0, 0, width, height);
  /* One pixel for each unit, so each of them is four on the panel. */
  struct wl_surface *child = wl_compositor_create_surface(compositor);
  struct wl_subsurface *sub =
      wl_subcompositor_get_subsurface(subcompositor, child, surface);
  wl_subsurface_set_position(sub, 100, 100);
  if (!direct && !four)
    wl_surface_attach(child, buffer(10, 10, 0xff123456, false), 0, 0);
  wl_surface_commit(child);
  wl_surface_commit(surface);
  wl_touch_add_listener(wl_seat_get_touch(seat), &touch_listener, NULL);
  if (!hwpad)
    wl_pointer_add_listener(wl_seat_get_pointer(seat), &pointer_listener, NULL);
  settle(display);
  expect("size at the scale", told_width, told_height, width / SCALE,
         height / SCALE);

  if (direct) {
    pictures[1] = buffer(width, height, 0, true);
    memory[1] = last_pixels;
    wl_buffer_add_listener(pictures[1], &buffer_listener, &is_back[1]);
    for (turn = 1; turn <= 20; turn++) {
      const int next = turn % 2;
      for (int i = 0; i < 200 && !is_back[next]; i++) {
        wl_display_roundtrip(display);
        usleep(1000);
      }
      if (!is_back[next]) {
        fprintf(stderr, "picture %d never came back\n", turn);
        return 1;
      }
      is_back[next] = false;
      for (int y = 0; y < height; y++)
        for (int x = 0; x < width; x++)
          memory[next][y * width + x] = pattern(x, y);
      wl_surface_attach(surface, pictures[next], 0, 0);
      wl_surface_damage(surface, 0, 0, width, height);
      ask_when(surface);
      wl_surface_commit(surface);
      wl_display_flush(display);
    }
    turn--;
    settle(display);
    expect("answers for 20 pictures, and their refresh", answers, told_refresh,
           20, 1000000000 / 90);
    /* The first again before the panel has let go of it: it stays in use. */
    for (int i = 0; i < 200 && !(is_back[0] || is_back[1]); i++) {
      wl_display_roundtrip(display);
      usleep(1000);
    }
    const int shown = is_back[0] ? 1 : 0, other = 1 - shown;
    is_back[0] = is_back[1] = false;
    wl_surface_attach(surface, pictures[other], 0, 0);
    wl_surface_commit(surface);
    wl_surface_attach(surface, pictures[shown], 0, 0);
    wl_surface_damage(surface, 0, 0, width, height);
    wl_surface_commit(surface);
    settle(display);
    expect("released while it is shown, and the other one", is_back[shown],
           is_back[other], 0, 1);
  }

  if (four) {
    struct wl_buffer *own[4];
    uint32_t *lines[4];
    bool back[4] = {true, true, true, true};
    for (int i = 0; i < 4; i++) {
      own[i] = buffer(width, height, 0, true);
      lines[i] = last_pixels;
      wl_buffer_add_listener(own[i], &buffer_listener, &back[i]);
    }
    for (turn = 1; turn <= 60; turn++) {
      int next = 0;
      while (next < 4 && !back[next])
        next++;
      if (next == 4) {
        fprintf(stderr,
                "picture %d: told to draw, and all four buffers are still "
                "with the server\n",
                turn);
        return 1;
      }
      back[next] = false;
      for (int x = 0; x < width; x++) /* a line is enough to be caught */
        lines[next][x] = pattern(x, 0);
      wl_surface_attach(surface, own[next], 0, 0);
      wl_surface_damage(surface, 0, 0, width, height);
      wl_callback_add_listener(wl_surface_frame(surface), &frame_listener,
                               NULL);
      wl_surface_commit(surface);
      told_to_draw = false;
      for (int i = 0; i < 2000 && !told_to_draw; i++) {
        wl_display_roundtrip(display);
        usleep(1000);
      }
      if (!told_to_draw) {
        fprintf(stderr, "picture %d: never told to draw the next\n", turn);
        return 1;
      }
    }
    return failed;
  }

  if (hwpad) {
    const char *touch = argv[3], *real = argv[4];
    for (int i = 0; i < 4; i++) { /* kept over new fingers; slot 4 has none */
      const struct input_event presses[] = {
          {.type = EV_ABS, .code = ABS_MT_SLOT, .value = i},
          {.type = EV_ABS, .code = ABS_MT_PRESSURE, .value = 50},
          {.type = EV_SYN, .code = SYN_REPORT}};
      send_events(real, presses, sizeof(presses));
    }
    settle(display);
    expect("a touchpad nobody uses is no mouse", seat_has & 1, 0, 0, 0);
    pad_at(real, 0, 400, 600, true);
    settle(display);
    expect("its first finger makes it one", seat_has & 1, 0, 1, 0);
    pad_at(real, 0, -1, 0, true);
    if (!(seat_has & WL_SEAT_CAPABILITY_POINTER))
      return 1; /* asking for a pointer would end us */
    struct wl_pointer *pointer = wl_seat_get_pointer(seat);
    wl_pointer_add_listener(pointer, &pointer_listener, NULL);
    zwp_pointer_gesture_pinch_v1_add_listener(
        zwp_pointer_gestures_v1_get_pinch_gesture(gestures, pointer),
        &pinch_listener, &pinch);
    settle(display);
    usleep(400000);
    const double x = width / 2 / 2.0, y = height / 2 / 2.0; /* the middle */
    const int downs = left_down;

    pad_two(real, 300, 500, 400, 500);
    pad_two(real, 300, 600, 400, 600);
    row_at(real, 2, -1, 0);
    settle(display);
    expect("two fingers scroll before the mouse ever moved", wheel < 0,
           right_down, 1, 0);
    pad_at(real, 4, 100, 100, false); /* a slot with no pressure: no finger */
    pad_at(real, 0, 400, 600, true);
    pad_at(real, 0, 500, 650, true);
    pad_at(real, 4, -1, 0, false);
    pad_at(real, 0, -1, 0, true);
    settle(display);
    expect("a finger moves the mouse as far as on the touchscreen", mouse_x,
           mouse_y, x + 75, y + 37.5);
    usleep(400000);
    pad_at(real, 0, 400, 600, true);
    pad_at(real, 0, -1, 0, true);
    usleep(300000);
    settle(display);
    expect("a tap clicks", left_down - downs, left_up, 1, 1);
    usleep(400000);
    pad_two(real, 500, 500, 500, 700);
    pad_two(real, 500, 450, 500, 750);
    pad_two(real, 500, 300, 500, 900);
    settle(display);
    expect("two that part pinch", pinch.begins, pinch.scale, 1, 2);
    row_at(real, 2, -1, 0);
    settle(display);

    /* The button under it. The kernel may send it before the fingers. */
    pad_at(real, 0, 400, 600, true);
    pad_button(real, 1);
    settle(display);
    expect("pressed down with one finger: left", left_down, left_up, 2, 1);
    pad_at(real, 0, 500, 600, true);
    settle(display);
    expect("and held it drags", mouse_x, mouse_y, x + 150, y + 37.5);
    pad_button(real, 0);
    pad_at(real, 0, -1, 0, true);
    usleep(300000);
    settle(display);
    expect("once, with no tap after it", left_down, left_up, 2, 2);
    const struct input_event press = {
        .type = EV_KEY, .code = BTN_LEFT, .value = 1};
    send_events(real, &press, sizeof(press));
    pad_two(real, 300, 500, 400, 500);
    settle(display);
    expect("with two fingers: right", right_down, right_up, 1, 0);
    row_at(real, 2, -1, 0);
    pad_button(real, 0);
    settle(display);
    expect("which is let go when they lifted first", right_down, right_up, 1,
           1);
    for (int i = 0; i < 3; i++)
      pad_at(real, i, 300 + 100 * i, 500, i == 2);
    pad_button(real, 1);
    pad_button(real, 0);
    row_at(real, 3, -1, 0);
    settle(display);
    expect("with three: middle", middle_down, middle_up, 1, 1);
    usleep(400000);

    /* The thumb presses at the bottom, not quite still, and a finger moves. */
    wheel = 0;
    pad_two(real, 500, 300, 500, 1000);
    pad_button(real, 1);
    pad_two(real, 400, 300, 501, 1000);
    settle(display);
    expect("a thumb far from the finger is no second one", left_down,
           right_down, 3, 1);
    expect("and does not slow the drag", mouse_x, mouse_y, x + 75, y + 37.5);
    expect("nor make it a scroll", wheel, 0, 0, 0);
    const struct input_event lost[] = {{.type = EV_SYN, .code = SYN_DROPPED},
                                       {.type = EV_SYN, .code = SYN_REPORT}};
    send_events(real, lost, sizeof(lost));
    settle(display);
    expect("events that got lost let the button go", left_down, left_up, 3, 3);
    pad_button(real, 0);
    row_at(real, 2, -1, 0);
    usleep(400000);

    /* The touchscreen is the touchscreen all the while. */
    for (int i = 0; i < 4; i++)
      pad_at(real, i, 300 + 100 * i, 500, i == 3);
    row_at(real, 4, -1, 0);
    finger_at(touch, 0, 401, 601, true);
    finger_at(touch, 0, -1, 0, true);
    settle(display);
    expect("four fingers tapped on it leave the touchscreen as it is", touch_x,
           touch_y, 200.5, 300.5);
    expect("and nothing else was clicked", left_down + right_down + middle_down,
           left_up + right_up + middle_up, 5, 5);
    usleep(400000);
    tap(touch, 4); /* a touchpad too now */
    for (int i = 0; i < 4; i++)
      pad_at(real, i, 300 + 100 * i, 500, i == 3);
    row_at(real, 4, -1, 0);
    settle(display);
    touch_x = touch_y = 0;
    finger_at(touch, 0, 401, 601, true);
    finger_at(touch, 0, -1, 0, true);
    settle(display);
    expect("in touchpad mode too", touch_x, touch_y, 0, 0);
    usleep(400000);

    /* Both are touchpads now, and each keeps to its own. */
    const int begins = pinch.begins, ends = pinch.ends;
    pad_two(real, 500, 500, 500, 700);
    pad_two(real, 500, 450, 500, 750);
    pad_two(real, 500, 400, 500, 800);
    finger_at(touch, 0, 401, 601, true); /* rests there: a hold */
    usleep(400000);
    finger_at(touch, 0, -1, 0, true);
    settle(display);
    expect("a finger that rests on one leaves the other's pinch alone",
           pinch.begins - begins, pinch.ends - ends, 1, 0);
    row_at(real, 2, -1, 0);
    settle(display);
    expect("which ends with its own fingers", pinch.ends - ends, 0, 1, 0);
    usleep(400000);
    const int held = left_down, let = left_up;
    pad_at(real, 0, 400, 600, true);
    pad_button(real, 1);
    tap(touch, 4); /* the touchscreen again */
    settle(display);
    expect("a held button stays down when the touchscreen's mode changes",
           left_down - held, left_up - let, 1, 0);
    pad_button(real, 0);
    pad_at(real, 0, 500, 1500, true);
    settle(display);
    const int control = open(argv[8], O_WRONLY | O_CLOEXEC);
    if (control < 0 || write(control, "scale 200\n", 10) != 10)
      perror(argv[8]);
    close(control);
    usleep(300000);
    settle(display);
    pad_at(real, 0, 501, 1500, true);
    settle(display);
    /* It is at the bottom, and the leap would be up by a third or more. */
    expect("a zoom under a resting finger does not make the mouse leap",
           mouse_y > 500, 0, 1, 0);
    return failed;
  }

  if (pad) {
    const char *touch = argv[3];
    if (gestures) {
      struct wl_pointer *pointer = wl_seat_get_pointer(seat);
      zwp_pointer_gesture_swipe_v1_add_listener(
          zwp_pointer_gestures_v1_get_swipe_gesture(gestures, pointer),
          &swipe_listener, &swipe);
      zwp_pointer_gesture_pinch_v1_add_listener(
          zwp_pointer_gestures_v1_get_pinch_gesture(gestures, pointer),
          &pinch_listener, &pinch);
      zwp_pointer_gesture_hold_v1_add_listener(
          zwp_pointer_gestures_v1_get_hold_gesture(gestures, pointer),
          &hold_listener, &hold);
    }
    const double x = width / 2 / 2.0, y = height / 2 / 2.0; /* the middle */
    finger_at(touch, 0, 400, 600, true);
    finger_at(touch, 0, 500, 650, true);
    finger_at(touch, 0, -1, 0, true);
    settle(display);
    expect("a finger moves the mouse, at 1.5 pixels a step", mouse_x, mouse_y,
           x + 75, y + 37.5);
    expect("and is no touch, and no click", touch_x + touch_y,
           left_down + left_up, 0, 0);
    usleep(400000);
    tap(touch, 1);
    usleep(300000); /* the release waits to see whether a drag follows */
    settle(display);
    expect("a tap is a click", left_down, left_up, 1, 1);
    usleep(400000);
    if (argc > 8) { /* the server's pid: it is busy while the finger lifts */
      left_down = left_up = 0;
      finger_at(touch, 0, 300, 800, true);
      usleep(20000);
      kill((pid_t)atoi(argv[8]), SIGSTOP);
      usleep(50000);
      finger_at(touch, 0, -1, 0, true);
      usleep(150000);
      kill((pid_t)atoi(argv[8]), SIGCONT);
      usleep(300000);
      settle(display);
      expect("so is one while the server was busy", left_down, left_up, 1, 1);
      left_down = left_up = 1;
      usleep(400000);
    }
    tap(touch, 2);
    usleep(300000);
    settle(display);
    expect("two fingers tap the right button", right_down, right_up, 1, 1);
    usleep(400000);
    finger_at(touch, 0, 300, 800, false);
    finger_at(touch, 1, 400, 800, true);
    finger_at(touch, 0, 300, 900, false);
    finger_at(touch, 1, 400, 900, true);
    finger_at(touch, 0, -1, 0, false);
    finger_at(touch, 1, -1, 0, true);
    settle(display);
    expect("two fingers going down scroll up, and click nothing", wheel < 0,
           right_down, 1, 1);
    expect("and the mouse stays", mouse_x, mouse_y, x + 75, y + 37.5);
    usleep(400000);
    tap(touch, 1);
    finger_at(touch, 0, 400, 600, true);
    finger_at(touch, 0, 500, 600, true);
    settle(display);
    /* Pressed once, as libinput does: a press, a release and a press would be
     * a double-click, and Plasma maximizes a window dragged by its title. */
    expect("a tap and a touch press the button once and hold it", left_down,
           left_up, 2, 1);
    expect("while the mouse moves", mouse_x, mouse_y, x + 150, y + 37.5);
    finger_at(touch, 0, -1, 0, true);
    settle(display);
    expect("until the finger lifts", left_down, left_up, 2, 2);
    usleep(400000);
    tap(touch, 1);
    tap(touch, 1);
    usleep(300000);
    settle(display);
    expect("two quick taps are two clicks: a double-click", left_down, left_up,
           4, 4);
    usleep(400000);
    /* The panel is 70 mm wide: 1.3 mm, a tap's slide, is 20 pixels of 1080. */
    tap(touch, 2);
    finger_at(touch, 0, 400, 600, true);
    finger_at(touch, 0, 500, 600, true);
    settle(display);
    expect("a two-finger tap and a touch hold the right button", right_down,
           right_up, 2, 1);
    expect("while the mouse moves", mouse_x, mouse_y, x + 225, y + 37.5);
    finger_at(touch, 1, 700, 900, true);
    usleep(150000);
    settle(display);
    expect("a second finger does not end the drag", right_down, right_up, 2, 1);
    row_at(touch, 2, -1, 0);
    settle(display);
    expect("lifting both does", right_down, right_up, 2, 2);
    usleep(400000);
    tap(touch, 3);
    usleep(300000);
    settle(display);
    expect("three fingers tap the middle button", middle_down, middle_up, 1, 1);
    tap(touch, 3);
    finger_at(touch, 0, 400, 600, true);
    finger_at(touch, 0, 300, 600, true);
    settle(display);
    expect("and hold it with a touch right after", middle_down, middle_up, 2,
           1);
    finger_at(touch, 0, -1, 0, true);
    settle(display);
    expect("until it lifts", middle_down, middle_up, 2, 2);
    usleep(400000);

    /* What is no tap. */
    finger_at(touch, 0, 400, 600, true);
    usleep(250000);
    finger_at(touch, 0, -1, 0, true);
    usleep(300000);
    finger_at(touch, 0, 400, 600, true);
    finger_at(touch, 0, 430, 600, true);
    finger_at(touch, 0, -1, 0, true);
    usleep(300000);
    settle(display);
    expect("a slow tap and one that slid click nothing", left_down, left_up, 4,
           4);

    /* A drag that runs out of glass: the finger may come back for more. */
    tap(touch, 1);
    finger_at(touch, 0, 900, 600, true);
    finger_at(touch, 0, 1060, 600, true);
    finger_at(touch, 0, -1, 0, true);
    settle(display);
    expect("a drag lifted at the edge goes on", left_down, left_up, 5, 4);
    finger_at(touch, 0, 500, 600, true);
    finger_at(touch, 0, 600, 600, true);
    usleep(400000);
    settle(display);
    expect("with a finger that comes back", left_down, left_up, 5, 4);
    finger_at(touch, 0, -1, 0, true);
    settle(display);
    expect("and ends away from it", left_down, left_up, 5, 5);
    usleep(400000);
    tap(touch, 1);
    finger_at(touch, 0, 900, 600, true);
    finger_at(touch, 0, 1060, 600, true);
    finger_at(touch, 0, -1, 0, true);
    usleep(400000);
    settle(display);
    expect("or when no finger comes", left_down, left_up, 6, 6);

    /* Swipes, pinches and holds. */
    const int clicks = left_down + right_down + middle_down;
    swipe = pinch = hold = (struct heard){0};
    row_at(touch, 3, 300, 800);
    row_at(touch, 3, 400, 800);
    row_at(touch, 3, 500, 840);
    settle(display);
    expect("three fingers swipe", swipe.begins, swipe.fingers, 1, 3);
    expect("as far as the mouse would go", swipe.dx, swipe.dy, 150, 30);
    row_at(touch, 3, -1, 0);
    settle(display);
    expect("and the swipe ends", swipe.ends, swipe.cancels, 1, 0);
    row_at(touch, 4, 300, 800);
    row_at(touch, 4, 300, 1000);
    settle(display);
    expect("four fingers swipe too", swipe.begins, swipe.fingers, 2, 4);
    expect("down", swipe.dx, swipe.dy, 0, 150);
    row_at(touch, 4, -1, 0);
    settle(display);
    expect("and that is no tap", swipe.ends, swipe.cancels, 2, 0);
    expect("nor a pinch", pinch.begins, 0, 0, 0);

    wheel = 0;
    two_at(touch, 500, 700, 500, 900);
    two_at(touch, 500, 650, 500, 950); /* tells what it is: scale 1 is here */
    two_at(touch, 500, 500, 500, 1100);
    settle(display);
    expect("two fingers that part pinch", pinch.begins, pinch.fingers, 1, 2);
    expect("to twice the size, with no scroll", pinch.scale, wheel, 2, 0);
    two_at(touch, 800, 800, 200, 800);
    settle(display);
    expect("a quarter turn clockwise", pinch.turned, pinch.scale, 90, 2);
    row_at(touch, 2, -1, 0);
    settle(display);
    expect("and the pinch ends", pinch.ends, pinch.cancels, 1, 0);

    two_at(touch, 500, 700, 500, 900);
    two_at(touch, 500, 650, 500, 950);
    two_at(touch, 500, 500, 500, 1100);
    finger_at(touch, 1, -1, 0, true);
    finger_at(touch, 1, 500, 700, true); /* 200 apart now, not 600 */
    settle(display);
    expect("a pinch whose finger lands anew keeps its size", pinch.scale,
           pinch.turned, 2, 0);
    two_at(touch, 500, 500, 500, 800);
    settle(display);
    expect("and goes on from it", pinch.scale, pinch.begins, 3, 2);
    row_at(touch, 2, -1, 0);
    settle(display);

    two_at(touch, 400, 800, 500, 800);
    usleep(160000);
    two_at(touch, 378, 800, 500, 800); /* so far a scroll */
    two_at(touch, 340, 800, 560, 800);
    settle(display);
    expect("a scroll that turns out to be a pinch", pinch.begins, pinch.ends, 3,
           2);
    row_at(touch, 2, -1, 0);
    settle(display);

    hold = (struct heard){0};
    row_at(touch, 3, 300, 800);
    settle(display);
    settle(display);
    expect("three fingers at rest hold", hold.begins, hold.fingers, 1, 3);
    row_at(touch, 3, 500, 800);
    settle(display);
    expect("until they move, which cancels it", hold.ends, hold.cancels, 1, 1);
    expect("for a swipe", swipe.begins, swipe.ends, 3, 2);
    /* The kernel lost events: where the fingers are is not known any more. */
    const struct input_event lost[] = {{.type = EV_SYN, .code = SYN_DROPPED},
                                       {.type = EV_SYN, .code = SYN_REPORT}};
    send_events(touch, lost, sizeof(lost));
    settle(display);
    expect("fingers taken away cancel the swipe", swipe.ends, swipe.cancels, 3,
           1);
    row_at(touch, 3, -1, 0);
    usleep(300000);
    settle(display);
    expect("no gesture clicks", left_down + right_down + middle_down, 0, clicks,
           0);
    tap(touch, 1);
    finger_at(touch, 0, 400, 600, true);
    finger_at(touch, 0, 500, 600, true);
    const struct input_event behind[] = {
        lost[0],
        lost[1],
        {.type = EV_ABS, .code = ABS_MT_TRACKING_ID, .value = -1},
        {.type = EV_SYN, .code = SYN_REPORT},
        {.type = EV_ABS, .code = ABS_MT_TRACKING_ID, .value = 90},
        {.type = EV_SYN, .code = SYN_REPORT},
        {.type = EV_ABS, .code = ABS_MT_TRACKING_ID, .value = -1},
        {.type = EV_SYN, .code = SYN_REPORT}};
    send_events(touch, behind, sizeof(behind));
    settle(display);
    expect("a drag whose finger is taken away lets go, and what was behind it "
           "in the queue is no tap",
           left_down, left_up, 7, 7);
    finger_at(touch, 0, -1, 0, true);
    usleep(400000);

    /* Another finger in the slot, with no packet in which the old one lifts. */
    finger_at(touch, 0, 700, 600, true);
    finger_at(touch, 0, 400, 600, true);
    settle(display);
    const double here_x = mouse_x, here_y = mouse_y;
    const struct input_event other[] = {
        {.type = EV_ABS, .code = ABS_MT_TRACKING_ID, .value = 77},
        {.type = EV_ABS, .code = ABS_MT_POSITION_X, .value = 900},
        {.type = EV_ABS, .code = ABS_MT_POSITION_Y, .value = 1500},
        {.type = EV_SYN, .code = SYN_REPORT}};
    send_events(touch, other, sizeof(other));
    settle(display);
    expect("a new finger in an old one's slot moves nothing", mouse_x, mouse_y,
           here_x, here_y);
    finger_at(touch, 0, -1, 0, true);
    usleep(400000);

    touch_x = touch_y = 0;
    tap(touch, 4);
    finger_at(touch, 0, 401, 601, true);
    finger_at(touch, 0, -1, 0, true);
    settle(display);
    expect("four fingers tap, and a finger is a touch again", touch_x, touch_y,
           200.5, 300.5);
    expect("that clicks nothing", left_down, right_down, 7, 2);
    usleep(400000);
    tap(touch, 3);
    finger_at(touch, 0, 403, 603, true);
    finger_at(touch, 0, -1, 0, true);
    settle(display);
    expect("three fingers do not", touch_x, touch_y, 201.5, 301.5);
    usleep(400000);
    for (int i = 0; i < 4; i++, usleep(80000)) /* as on a piano's keys */
      finger_at(touch, i, 300 + 100 * i, 800, true);
    for (int i = 0; i < 4; i++, usleep(80000))
      finger_at(touch, i, -1, 0, true);
    finger_at(touch, 0, 405, 605, true);
    finger_at(touch, 0, -1, 0, true);
    settle(display);
    expect("nor do four that take their time", touch_x, touch_y, 202.5, 302.5);
    usleep(400000);
    tap(touch, 4);
    const double before_x = mouse_x, before_y = mouse_y;
    finger_at(touch, 0, 400, 600, true);
    finger_at(touch, 0, 400, 500, true);
    finger_at(touch, 0, -1, 0, true);
    settle(display);
    expect("and after four more it moves the mouse", mouse_x, mouse_y, before_x,
           before_y - 75);

    /* A window that goes in the middle of a swipe still hears it end. */
    row_at(touch, 3, 300, 800);
    row_at(touch, 3, 400, 800);
    settle(display);
    xdg_toplevel_destroy(toplevel);
    xdg_surface_destroy(xdg);
    wl_surface_destroy(surface);
    row_at(touch, 3, 500, 800);
    row_at(touch, 3, -1, 0);
    settle(display);
    expect("a swipe ends without its window", swipe.begins, swipe.ends, 4, 4);
    return failed;
  }

  const uint8_t *panel = panel_open(argv[2], width, height);
  int wrong = 0;
  for (int y = 0; y < height; y++)
    for (int x = 0; x < width; x++) {
      const bool in_child =
          !direct && x >= 200 && x < 220 && y >= 200 && y < 220;
      wrong += panel_at(panel, width, x, y) !=
               (in_child ? 0xff123456 : pattern(x, y));
    }
  if (wrong) {
    fprintf(stderr, "%d wrong pixels\n", wrong);
    failed = 1;
  }

  const struct input_event finger[] = {
      {.type = EV_ABS, .code = ABS_MT_SLOT, .value = 0},
      {.type = EV_ABS, .code = ABS_MT_TRACKING_ID, .value = 1},
      {.type = EV_ABS, .code = ABS_MT_POSITION_X, .value = 401},
      {.type = EV_ABS, .code = ABS_MT_POSITION_Y, .value = 601},
      {.type = EV_SYN, .code = SYN_REPORT}};
  send_events(argv[3], finger, sizeof(finger));
  settle(display);
  expect("finger", touch_x, touch_y, 200.5, 300.5);

  /* From the middle of the panel, at 1.5 pixels a step. */
  const struct input_event mouse[] = {
      {.type = EV_REL, .code = REL_X, .value = 100},
      {.type = EV_REL, .code = REL_Y, .value = 50},
      {.type = EV_SYN, .code = SYN_REPORT}};
  send_events(argv[4], mouse, sizeof(mouse));
  settle(display);
  expect("mouse", mouse_x, mouse_y, (width / 2 + 150) / 2.0,
         (height / 2 + 75) / 2.0);
  /* The mouse's cursor is shown as it was drawn, whatever the window's scale:
   * a nested KWin or wlroots draws it for its own scale already. */
  if (!direct) {
    const uint32_t colour = 0xff654321;
    struct wl_surface *cursor = wl_compositor_create_surface(compositor);
    wl_surface_attach(cursor, buffer(10, 10, colour, false), 0, 0);
    wl_surface_commit(cursor);
    wl_pointer_set_cursor(wl_seat_get_pointer(seat), 0, cursor, 0, 0);
    settle(display);
    const int at_x = width / 2 + 150, at_y = height / 2 + 75;
    uint32_t got[2];
    for (int i = 0; i < 2; i++)
      got[i] = panel_at(panel, width, at_x + 5 + 10 * i, at_y + 5 + 10 * i);
    expect("a cursor of 10 pixels is 10 on the panel", got[0] == colour,
           got[1] == colour, 1, 0);
  }
  /* A commit that changes nothing still wants to hear. */
  const int before = answers;
  shown_answers = 0;
  ask_when(surface);
  wl_surface_commit(surface);
  settle(display);
  expect("an answer for a commit without changes", answers - before,
         shown_answers, 1, 1);
  return failed;
}
