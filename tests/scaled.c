/* Copyright (C) 2026 ravindu644 <droidcasts@protonmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later */
/* A window that draws at twice its size, like a scaled KWin. It has to fill the
 * panel pixel for pixel, and to be touched in its own units. usage: scaled
 * SOCKET IMAGE TOUCH_FIFO DEVICE_FIFO WIDTH HEIGHT [dmabuf | direct | four |
 * pad | small]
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
 * tall the shm one still reaches under the keyboard. */
#include "../src/server/menu.h"
#include "../src/server/osk.h"
#include "../src/server/ring.h"

#include <fcntl.h>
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
static struct xdg_wm_base *base;
static struct zwp_linux_dmabuf_v1 *dmabuf;
static struct wp_presentation *presentation;
static struct wp_viewporter *viewporter;
static struct wp_single_pixel_buffer_manager_v1 *pixels;
static int answers, shown_answers;
static uint32_t told_refresh;
static int told_width, told_height, told_times;
static double touch_x, touch_y, mouse_x, mouse_y, wheel;
static int touch_downs;
static int left_down, left_up, right_down, right_up, middle_down, middle_up;
static struct zwp_pointer_gestures_v1 *gestures;
/* One kind of gesture, as the client heard of it. */
struct heard {
  int begins, fingers, ends, cancels;
  double dx, dy, scale, turned;
};
static struct heard swipe, pinch, hold;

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
  else if (!strcmp(interface, wl_seat_interface.name))
    seat = wl_registry_bind(registry, name, &wl_seat_interface, 1);
  else if (!strcmp(interface, xdg_wm_base_interface.name))
    base = wl_registry_bind(registry, name, &xdg_wm_base_interface, 3);
  else if (!strcmp(interface, wp_presentation_interface.name))
    presentation =
        wl_registry_bind(registry, name, &wp_presentation_interface, 1);
  else if (!strcmp(interface, wp_viewporter_interface.name))
    viewporter = wl_registry_bind(registry, name, &wp_viewporter_interface, 1);
  else if (!strcmp(interface, wp_single_pixel_buffer_manager_v1_interface.name))
    pixels = wl_registry_bind(registry, name,
                              &wp_single_pixel_buffer_manager_v1_interface, 1);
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
static const struct xdg_toplevel_listener toplevel_listener = {
    .configure = size, .close = closed};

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
}
static void moved(void *data, struct wl_touch *touch, uint32_t time, int id,
                  wl_fixed_t x, wl_fixed_t y) {
  down(data, touch, 0, time, NULL, id, x, y);
}
static void nothing(void *data, struct wl_touch *touch) {
  (void)data;
  (void)touch;
}
static const struct wl_touch_listener touch_listener = {.down = down,
                                                        .up = up,
                                                        .motion = moved,
                                                        .frame = nothing,
                                                        .cancel = nothing};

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
static void leave(void *data, struct wl_pointer *pointer, uint32_t serial,
                  struct wl_surface *surface) {
  (void)data;
  (void)pointer;
  (void)serial;
  (void)surface;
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

static void send_events(const char *path, const struct input_event *events,
                        size_t bytes) {
  const int fd = open(path, O_WRONLY | O_CLOEXEC);
  if (fd < 0 || write(fd, events, bytes) != (ssize_t)bytes)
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

/* The keys a wl_keyboard got, as pressed and released. */
static uint32_t keys_got[32];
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
  if (keys_count < 32)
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
/* Zygone's keyboard, opened from the menu's More with three taps. turn: the
 * panel is on its side, and glass_w is its width then. */
static void open_keyboard(struct wl_display *display, const char *touch,
                          int width, int height, int turn, int glass_w) {
  const double u = menu_u(width, height);
  double bx, by, cx, cy;
  menu_button_at(width, height, 0, MENU_RIGHT, MENU_PLACE, &bx, &by);
  menu_card_at(width, height, bx, by, &cx, &cy);
  const double taps[][2] = {
      {bx, by},
      {cx + (menu_tab_x(MENU_MORE) + MENU_TAB_W / 2.0) * u,
       cy + (MENU_TAB_Y + MENU_TAB_H / 2.0) * u},
      {cx + (MENU_LIST_X + 100) * u,
       cy + (MENU_LIST_Y + MENU_ROW_H / 2.0) * u}};
  for (int i = 0; i < 3; i++) {
    const int x = (int)taps[i][0], y = (int)taps[i][1];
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
             small = argc > 7 && !strcmp(argv[7], "small"),
             late = argc > 7 && !strcmp(argv[7], "late"),
             turned = argc > 8 && !strcmp(argv[7], "turned"),
             turning = argc > 7 && !strcmp(argv[7], "turning"),
             viewport = argc > 7 && !strcmp(argv[7], "viewport"),
             pixel = argc > 7 && !strcmp(argv[7], "pixel"),
             liar = argc > 7 && !strcmp(argv[7], "liar"),
             menu = argc > 7 && !strcmp(argv[7], "menu"),
             scroll = argc > 7 && !strcmp(argv[7], "scroll"),
             more = scroll || (argc > 7 && !strcmp(argv[7], "more")),
             ghost = argc > 7 && !strcmp(argv[7], "ghost"),
             hidden = argc > 8 && !strcmp(argv[7], "hidden"),
             volume = argc > 7 && !strcmp(argv[7], "volume"),
             keyboard = argc > 7 && !strcmp(argv[7], "keyboard"),
             under = argc > 7 && !strcmp(argv[7], "under"),
             kwin = argc > 7 && !strcmp(argv[7], "kwin"),
             overlay = kwin && argc > 8 && !strcmp(argv[8], "overlay"),
             window = kwin && argc > 8 && !strcmp(argv[8], "window"),
             gpu_memory = argc > 7 && !pad && !small && !late && !turned &&
                          !turning && !viewport && !pixel && !liar && !menu &&
                          !more && !ghost && !hidden && !volume && !keyboard,
             direct = gpu_memory && !strcmp(argv[7], "direct"),
             four = gpu_memory && !strcmp(argv[7], "four");
  int width = atoi(argv[5]), height = atoi(argv[6]);
  /* turned: WIDTH and HEIGHT are the glass's, then TURN and ZOOM. The window
   * sees the glass turned, and ZOOM percent as large. */
  const int glass_w = width, glass_h = height,
            view_turn = turned ? atoi(argv[8]) : 0,
            zoom = turned && argc > 9 ? atoi(argv[9]) : 100;
  const int keys_turn = keyboard && argc > 8 ? atoi(argv[8]) : 0;
  if (keys_turn) {
    width = glass_h;
    height = glass_w;
  }
  if (turned) {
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
    wl_surface_attach(surface, buffer(width, height, 0, false), 0, 0);
    wl_surface_commit(surface);
    settle(display);
    expect("and not again when it has that size", told_times - before, 0, 1, 0);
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
    /* The phone's volume keys, while the guest is shown: a press and a release
     * of each for the window with the keyboard, on a phone with no keyboard of
     * its own. The fake panel taps Volume Up and then Down 1.5 seconds in. */
    wl_keyboard_add_listener(wl_seat_get_keyboard(seat), &keyboard_listener,
                             NULL);
    wl_surface_attach(surface, buffer(width, height, 0xff102030, false), 0, 0);
    wl_surface_commit(surface);
    for (int i = 0; i < 60 && keys_count < 4; i++) {
      usleep(50000);
      settle(display);
    }
    expect("taps heard", keys_count, 0, 4, 0);
    expect("Volume Up, down and up", keys_got[0], keys_got[1],
           KEY_VOLUMEUP * 2 + 1, KEY_VOLUMEUP * 2);
    expect("Volume Down, down and up", keys_got[2], keys_got[3],
           KEY_VOLUMEDOWN * 2 + 1, KEY_VOLUMEDOWN * 2);
    return failed;
  }

  if (keyboard) {
    /* Zygone's own keyboard, opened from the menu's More: the window is told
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
                                      KEY_CAPSLOCK * 2}; /* off */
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
    kill(panel_pid, SIGUSR2);
    settle(display);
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
    double bx, by, cx, cy;
    menu_button_at(width, height, 0, MENU_RIGHT, MENU_PLACE, &bx, &by);
    ghost_tap_at(argv[3], (int)bx, (int)by);
    settle(display);
    const double u = menu_u(width, height);
    menu_card_at(width, height, bx, by, &cx, &cy);
    expect("a tap on the handle: the card",
           (panel_at(panel, width, (int)(cx + 6 * u), (int)(cy + 100 * u)) &
            0xf0f0f0) == 0,
           0, 1, 0);
    ghost_tap_at(argv[3], (int)(cx + (MENU_STAGE_X + MENU_KEY_RIGHT) * u),
                 (int)(cy + (MENU_STAGE_Y + MENU_KEY_Y) * u));
    for (int i = 0; i < 30 && told_width == width; i++)
      settle(display);
    expect("Zoom's plus: the size told", told_width, told_height,
           width * 100 / 125, height * 100 / 125);
    return failed;
  }

  if (menu) {
    /* Zygone's menu: the handle shows, a tap opens the card, Zoom's plus
     * zooms, a finger held on the handle moves it to the other side, a tap
     * beside the card closes it, a swipe in from the handle opens it before
     * the finger lifts, and the window hears none of it. Touches are on the
     * glass, which is the panel until the zoom. */
    wl_surface_attach(surface, buffer(width, height, 0xff102030, false), 0, 0);
    wl_surface_commit(surface);
    wl_touch_add_listener(wl_seat_get_touch(seat), &touch_listener, NULL);
    settle(display);
    touch_x = -1;
    const uint8_t *panel = panel_open(argv[2], width, height);
    double bx, by, cx, cy;
    menu_button_at(width, height, 0, MENU_RIGHT, MENU_PLACE, &bx, &by);
    expect("the handle: its light line",
           (panel_at(panel, width, (int)bx, (int)by) & 0xff) > 0xc0, 0, 1, 0);
    tap_at(argv[3], (int)bx, (int)by);
    settle(display);
    double u = menu_u(width, height);
    menu_card_at(width, height, bx, by, &cx, &cy);
    expect("a tap: the card",
           (panel_at(panel, width, (int)(cx + 6 * u), (int)(cy + 100 * u)) &
            0xf0f0f0) == 0,
           0, 1, 0);
    tap_at(argv[3], (int)(cx + (MENU_STAGE_X + MENU_KEY_RIGHT) * u),
           (int)(cy + (MENU_STAGE_Y + MENU_KEY_Y) * u));
    for (int i = 0; i < 30 && told_width == width; i++)
      settle(display);
    const int zoomed_w = width * 100 / 125, zoomed_h = height * 100 / 125;
    expect("Zoom's plus: the size told", told_width, told_height, zoomed_w,
           zoomed_h);
    tap_at(argv[3], width - 80, 80); /* beside the card: closed */
    settle(display);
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
    panel = panel_open(argv[2], zoomed_w, zoomed_h);
    u = menu_u(zoomed_w, zoomed_h);
    double lx, ly;
    menu_button_at(zoomed_w, zoomed_h, 0, 0, 0, &lx, &ly);
    ly = (by + 68) / 1.25;
    expect("held and dragged: on the left",
           (panel_at(panel, zoomed_w, (int)lx, (int)ly) & 0xff) > 0xc0, 0, 1,
           0);
    tap_at(argv[3], (int)(lx * 1.25), (int)(ly * 1.25));
    settle(display);
    menu_card_at(zoomed_w, zoomed_h, lx, ly, &cx, &cy);
    const int probe_x = (int)(cx + 6 * u), probe_y = (int)(cy + 100 * u);
    expect("a tap on it there: the card",
           (panel_at(panel, zoomed_w, probe_x, probe_y) & 0xf0f0f0) == 0, 0, 1,
           0);
    tap_at(argv[3], width - 80, 80);
    settle(display);
    expect("a tap beside it closes it",
           panel_at(panel, zoomed_w, probe_x, probe_y), 0, 0xff102030u, 0);
    finger_at(argv[3], 0, (int)(lx * 1.25), (int)(ly * 1.25), true);
    finger_at(argv[3], 0, (int)((lx + 30 * u) * 1.25), (int)(ly * 1.25), true);
    settle(display);
    expect("a swipe in: the card, before the finger lifts",
           (panel_at(panel, zoomed_w, probe_x, probe_y) & 0xf0f0f0) == 0, 0, 1,
           0);
    finger_at(argv[3], 0, -1, 0, true);
    settle(display);
    expect("no touch reached the window", touch_x, 0, -1, 0);
    return failed;
  }

  if (more) {
    /* The menu's More list, on a phone whose camera takes the TOP lines above
     * the glass: Brightness's plus asks for 10 more, and "Use the camera area"
     * gives the window those lines. Touches are on the touchscreen, which
     * covers the camera's lines too. */
    const int top = atoi(argv[8]);
    wl_surface_attach(surface, buffer(width, height, 0xff102030, false), 0, 0);
    wl_surface_commit(surface);
    settle(display);
    const double u = menu_u(width, height);
    double bx, by, cx, cy;
    menu_button_at(width, height, 0, MENU_RIGHT, MENU_PLACE, &bx, &by);
    menu_card_at(width, height, bx, by, &cx, &cy);
    tap_at(argv[3], (int)bx, (int)by + top);
    settle(display);
    tap_at(argv[3], (int)(cx + (menu_tab_x(MENU_MORE) + MENU_TAB_W / 2.0) * u),
           (int)(cy + (MENU_TAB_Y + MENU_TAB_H / 2.0) * u) + top);
    settle(display);
    if (scroll) {
      /* A finger down on the list and 40 moves up, all read at once as a phone
       * reads a backlog: drawn a few times, not 40 (run.sh counts). At the
       * bottom of the list, Android's Return is where Brightness was. */
      struct input_event burst[2 + 41 * 2 + 2];
      size_t n = 0;
      const int lx = (int)(cx + (MENU_LIST_X + 100) * u),
                ly = (int)(cy + (MENU_LIST_Y + MENU_ROW_H * 2.5) * u) + top;
      burst[n++] =
          (struct input_event){.type = EV_ABS, .code = ABS_MT_TRACKING_ID};
      burst[n++] = (struct input_event){
          .type = EV_ABS, .code = ABS_MT_POSITION_X, .value = lx};
      for (int i = 0; i <= 40; i++) {
        burst[n++] = (struct input_event){.type = EV_ABS,
                                          .code = ABS_MT_POSITION_Y,
                                          .value = ly - (int)(i * 2 * u)};
        burst[n++] = (struct input_event){.type = EV_SYN, .code = SYN_REPORT};
      }
      burst[n++] = (struct input_event){
          .type = EV_ABS, .code = ABS_MT_TRACKING_ID, .value = -1};
      burst[n++] = (struct input_event){.type = EV_SYN, .code = SYN_REPORT};
      send_events(argv[3], burst, n * sizeof(burst[0]));
      settle(display);
      tap_at(argv[3], (int)(cx + (MENU_LIST_X + 260) * u),
             (int)(cy + (MENU_LIST_Y + MENU_LIST_H - MENU_ROW_H / 2.0) * u) +
                 top);
      settle(display);
      return failed;
    }
    tap_at(argv[3], (int)(cx + (MENU_LIST_X + MENU_BRIGHTER_X) * u),
           (int)(cy + (MENU_LIST_Y + MENU_ROW_H * 2.5) * u) + top);
    settle(display);
    tap_at(argv[3], (int)(cx + (MENU_LIST_X + 100) * u),
           (int)(cy + (MENU_LIST_Y + MENU_ROW_H * 1.5) * u) + top);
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
    send_events(touch, lost, sizeof(lost));
    settle(display);
    expect("a drag whose finger is taken away lets go", left_down, left_up, 7,
           7);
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
