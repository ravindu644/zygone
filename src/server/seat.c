/* Copyright (C) 2026 ravindu644 <droidcasts@protonmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "../include/control.h"
#include "internal.h"

#include <errno.h>
#include <linux/input.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

struct finger {
  int id;   /* from the kernel, -1 when lifted */
  int x, y; /* in the touchscreen's own units */
  int pressure;
  bool changed;

  bool touching;

  struct surface
      *surface; /* where it went down, NULL if nowhere or gone since */
  struct wl_listener surface_destroyed;
  int surface_x, surface_y, surface_scale;
  bool down;
  bool menu; /* went down on Zygone's menu or its handle: never the guest's */
  bool keys; /* went down on Zygone's keyboard: the same */
};

struct touch_device {
  struct server *server;
  struct wl_event_source *source;
  int fd, max_x, max_y, slot;
  bool pressure; /* it has the axis: a slot without pressure is no finger */
  bool clocked;  /* its events carry the time of now_ms()'s clock */
  uint32_t time; /* of the packet at hand */
  struct finger fingers[MAX_FINGERS];
  struct pad *pad;       /* the server's, or a real touchpad's own */
  struct touchpad shape; /* a real touchpad's, no width for the touchscreen */
  struct pad own;
};

/* Every wl_touch of the client that owns the finger's surface. */
#define FOR_EACH_TOUCH(t, finger, server)                                      \
  wl_resource_for_each(                                                        \
      t, &(server)->touches) if ((finger)->surface &&                          \
                                 wl_resource_get_client(t) ==                  \
                                     wl_resource_get_client(                   \
                                         (finger)->surface->resource))

/* From the panel to the units of the surface under the finger. */
static wl_fixed_t to_surface(const struct finger *finger, double panel,
                             int surface) {
  return wl_fixed_from_double((panel - surface) / finger->surface_scale);
}

static void finger_forget(struct finger *finger) {
  if (finger->surface)
    wl_list_remove(&finger->surface_destroyed.link);
  finger->surface = NULL;
}

static void finger_surface_gone(struct wl_listener *listener, void *data) {
  (void)data;
  struct finger *finger = wl_container_of(listener, finger, surface_destroyed);
  finger_forget(finger);
}

static void finger_down(struct server *server, struct finger *finger, int index,
                        uint32_t time, double x, double y) {
  const struct placed *placed = placed_at(server, x, y);
  finger->down = true;
  struct surface *surface = placed ? placed->surface : NULL;
  pointer_hide(server);
  popups_dismiss(server,
                 surface ? wl_resource_get_client(surface->resource) : NULL);
  if (!surface)
    return;
  finger->surface = surface;
  finger->surface_x = placed->x;
  finger->surface_y = placed->y;
  finger->surface_scale = placed->scale;
  finger->surface_destroyed.notify = finger_surface_gone;
  wl_signal_add(&surface->destroyed, &finger->surface_destroyed);
  const uint32_t serial = wl_display_next_serial(server->display);
  struct wl_resource *touch;
  FOR_EACH_TOUCH(touch, finger, server)
  wl_touch_send_down(touch, serial, time, surface->resource, index,
                     to_surface(finger, x, finger->surface_x),
                     to_surface(finger, y, finger->surface_y));
}

static void finger_up(struct server *server, struct finger *finger, int index,
                      uint32_t time) {
  const uint32_t serial = wl_display_next_serial(server->display);
  struct wl_resource *touch;
  FOR_EACH_TOUCH(touch, finger, server)
  wl_touch_send_up(touch, serial, time, index);
  finger->down = false;
}

/* Android's rule: a slot in use with no pressure is a hovering finger, not a
 * touch. Some touchscreens open every slot on each tap and give pressure only
 * to the fingers there are. */
static bool pressed(const struct touch_device *device,
                    const struct finger *finger) {
  return finger->id >= 0 && (!device->pressure || finger->pressure > 0);
}

static void add_capabilities(struct server *server, uint32_t more) {
  const uint32_t had = server->capabilities;
  server->capabilities |= more;
  struct wl_resource *seat;
  if (server->capabilities != had)
    wl_resource_for_each(seat, &server->seats)
        wl_seat_send_capabilities(seat, server->capabilities);
}

/* A real touchpad's packet: its place on the panel is nowhere, so neither the
 * menu nor a client's touch has a part in it. */
static void end_pad_packet(struct touch_device *device) {
  struct server *server = device->server;
  struct pad *pad = device->pad;
  const struct touchpad *shape = &device->shape;
  const double pixels =
      (double)server->panel->width / server->panel->width_mm; /* in a mm */
  bool used = pad->keys[0] || pad->keys[1] || pad->keys[2];
  pad->width = shape->width_mm * pixels;
  pad->height = shape->height_mm * pixels;
  for (int i = 0; i < MAX_FINGERS; i++) {
    struct finger *finger = &device->fingers[i];
    const bool on = pressed(device, finger);
    used |= on;
    if (finger->changed)
      touchpad_finger(
          pad, i, on,
          ((double)finger->x - shape->x) * pad->width / shape->width,
          ((double)finger->y - shape->y) * pad->height / shape->height);
    finger->changed = false;
  }
  /* Only now, not when it was found: Samsung's phones have a touchpad that
   * nobody ever uses, and a desktop would take it for a mouse. */
  if (used)
    add_capabilities(server, WL_SEAT_CAPABILITY_POINTER);
  if (used && (!server->pointer.visible || !server->pointer.focus)) {
    server->pointer.behind = false;
    pointer_motion(server, 0, 0); /* a scroll may come first */
    pointer_frame(server);
  }
  touchpad_packet(pad);
}

/* From a device that lies on the glass, whose axes are of_x and of_y long, to
 * the picture: below the camera's lines, and then turned and zoomed as the
 * picture is, as the device does neither. */
static void from_glass(const struct panel *panel, double at_x, double of_x,
                       double at_y, double of_y, double *x, double *y) {
  const int glass_w = panel->glass.width, glass_h = panel->glass.height;
  const double gx = at_x * glass_w / of_x;
  const double gy = at_y * (glass_h + panel->top) / of_y - panel->top;
  const double zoom = (panel->zoom > 0 ? panel->zoom : 100) / 100.0;
  *x = (panel->turn == 90    ? gy
        : panel->turn == 180 ? glass_w - gx
        : panel->turn == 270 ? glass_h - gy
                             : gx) /
       zoom;
  *y = (panel->turn == 90    ? glass_w - gx
        : panel->turn == 180 ? glass_h - gy
        : panel->turn == 270 ? gx
                             : gy) /
       zoom;
}

static void end_packet(struct touch_device *device) {
  struct server *server = device->server;
  if (device->shape.width) {
    end_pad_packet(device);
    return;
  }
  struct wl_resource *touch;
  struct wl_client *clients[MAX_FINGERS] = {0};
  const bool pad = server->pad.on;
  for (int i = 0; i < MAX_FINGERS; i++) {
    struct finger *finger = &device->fingers[i];
    if (!finger->changed)
      continue;
    finger->changed = false;
    double x, y;
    from_glass(server->panel, finger->x, device->max_x + 1.0, finger->y,
               device->max_y + 1.0, &x, &y);
    if (pressed(device, finger) && !finger->touching && !finger->down)
      finger->menu = menu_wants(server, x, y);
    if (finger->menu) {
      menu_finger(server, pressed(device, finger), x, y);
      /* Still touching while it is down: else its next move would be taken
       * for a new finger, and one that slid off the handle went to the guest
       * in the middle of it. */
      finger->menu = finger->touching = pressed(device, finger);
      continue;
    }
    if (pressed(device, finger) && !finger->touching && !finger->down)
      finger->keys = osk_wants(server, i, x, y);
    if (finger->keys) { /* it stays on its key wherever it moves */
      finger->keys = finger->touching = pressed(device, finger);
      if (!finger->keys)
        osk_lift(server, i);
      continue;
    }
    const bool on = pressed(device, finger);
    finger->touching = on;
    touchpad_finger(&server->pad, i, on, x, y);
    if (pad)
      continue;
    if (on && !finger->down) {
      finger_down(server, finger, i, device->time, x, y);
    } else if (!on && finger->down) {
      finger_up(server, finger, i, device->time);
    } else {
      FOR_EACH_TOUCH(touch, finger, server)
      wl_touch_send_motion(touch, device->time, i,
                           to_surface(finger, x, finger->surface_x),
                           to_surface(finger, y, finger->surface_y));
    }
    if (finger->surface)
      clients[i] = wl_resource_get_client(finger->surface->resource);
    if (!finger->down)
      finger_forget(finger);
  }
  wl_resource_for_each(touch, &server->touches) {
    for (int i = 0; i < MAX_FINGERS; i++) {
      if (clients[i] == wl_resource_get_client(touch)) {
        wl_touch_send_frame(touch);
        break;
      }
    }
  }
  touchpad_packet(&server->pad);
}

/* The fingers are taken away: a lift would be a tap where they are. */
static void lift_all(struct touch_device *device) {
  struct wl_resource *touch;
  wl_resource_for_each(touch, &device->server->touches) {
    for (int i = 0; i < MAX_FINGERS; i++) {
      const struct surface *surface = device->fingers[i].surface;
      if (surface && wl_resource_get_client(surface->resource) ==
                         wl_resource_get_client(touch)) {
        wl_touch_send_cancel(touch);
        break;
      }
    }
  }
  for (int i = 0; i < MAX_FINGERS; i++) {
    finger_forget(&device->fingers[i]);
    device->fingers[i].changed = device->fingers[i].down = false;
    device->fingers[i].touching = false;
    if (device->fingers[i].menu)
      menu_cancel(device->server); /* taken away, not a tap */
    device->fingers[i].menu = false;
    if (device->fingers[i].keys)
      osk_cancel(device->server, i); /* its key would stay down */
    device->fingers[i].keys = false;
    device->fingers[i].id = -1;
  }
  touchpad_cancel(device->pad);
  end_packet(device);
}

/* The kernel only tells what changes: a slot when it is another one than
 * before, a position when it moved. So whoever missed events has to ask where
 * things are. Fingers that are down now stay unknown until they are lifted. */
static void ask_device(struct touch_device *device) {
  struct {
    uint32_t code;
    int values[MAX_FINGERS];
  } x = {.code = ABS_MT_POSITION_X}, y = {.code = ABS_MT_POSITION_Y},
    pressure = {.code = ABS_MT_PRESSURE};
  struct input_absinfo slot;
  if (ioctl(device->fd, EVIOCGABS(ABS_MT_SLOT), &slot) == 0)
    device->slot = slot.value;
  const bool has_x = ioctl(device->fd, EVIOCGMTSLOTS(sizeof(x)), &x) >= 0,
             has_y = ioctl(device->fd, EVIOCGMTSLOTS(sizeof(y)), &y) >= 0,
             has_pressure = device->pressure &&
                            ioctl(device->fd, EVIOCGMTSLOTS(sizeof(pressure)),
                                  &pressure) >= 0;
  for (int i = 0; i < MAX_FINGERS; i++) {
    struct finger *finger = &device->fingers[i];
    finger->id = -1;
    finger->changed = false;
    if (has_x)
      finger->x = x.values[i];
    if (has_y)
      finger->y = y.values[i];
    if (has_pressure)
      finger->pressure = pressure.values[i];
  }
}

/* The kernel lost events. What still waits is thrown away first: it is older
 * than the answer, which names the slot of the last packet, and a finger of
 * the next one would go into that. */
static void start_anew(struct touch_device *device) {
  struct input_event old[64];
  lift_all(device);
  while (read(device->fd, old, sizeof(old)) > 0) {
  }
  ask_device(device);
}

/* When the finger was there, not when the server got to it: that can be a whole
 * frame later, and a desktop that takes a swipe's speed from two packets read
 * at once would throw its list. */
static uint32_t event_ms(const struct touch_device *device,
                         const struct input_event *event) {
  if (!device->clocked)
    return (uint32_t)now_ms();
  return (uint32_t)((int64_t)event->input_event_sec * 1000 +
                    event->input_event_usec / 1000);
}

/* send is false while the panel is off. What the touchscreen says then is
 * still followed, or the first touch after it would be put into the wrong
 * slot. */
static void handle(struct touch_device *device, const struct input_event *event,
                   bool send) {
  device->time = event_ms(device, event);
  if (event->type == EV_SYN && event->code == SYN_REPORT) {
    if (send) {
      struct server *server = device->server;
      end_packet(device);
      if (server->events.active) /* half a ms of calls: nobody waits for it */
        server->events.active(server->events.data, true);
    } else /* a finger that rests on the dark panel is no touch when it wakes */
      for (int i = 0; i < MAX_FINGERS; i++)
        device->fingers[i].changed = device->fingers[i].touching = false,
        device->fingers[i].id = -1;
    return;
  }
  if (device->shape.width && event->type == EV_KEY && event->code >= BTN_LEFT &&
      event->code <= BTN_MIDDLE)
    device->pad->keys[event->code - BTN_LEFT] = event->value && send;
  if (event->type != EV_ABS)
    return;
  if (event->code == ABS_MT_SLOT) {
    device->slot = event->value;
    return;
  }
  if (device->slot < 0 || device->slot >= MAX_FINGERS)
    return;
  struct finger *finger = &device->fingers[device->slot];
  switch (event->code) {
  case ABS_MT_TRACKING_ID:
    /* A new finger in a slot whose old one was never lifted in a packet of its
     * own. */
    if (event->value >= 0 && finger->id != event->value) {
      finger->touching = false; /* its place says nothing of the old one's */
      touchpad_lift(device->pad, device->slot);
      if (finger->down) {
        finger_up(device->server, finger, device->slot, device->time);
        finger_forget(finger);
      }
      if (finger->menu)
        menu_cancel(device->server);
      if (finger->keys) /* or its key would stay down for ever */
        osk_lift(device->server, device->slot);
      finger->menu = finger->keys = false;
    }
    finger->id = event->value;
    break;
  case ABS_MT_POSITION_X:
    finger->x = event->value;
    break;
  case ABS_MT_POSITION_Y:
    finger->y = event->value;
    break;
  case ABS_MT_PRESSURE: /* kept over a new tracking id, as the kernel does */
    finger->pressure = event->value;
    break;
  default:
    return;
  }
  finger->changed = true;
}

static void handle_all(struct touch_device *device,
                       const struct input_event *events, size_t count,
                       bool send) {
  for (size_t i = 0; i < count; i++) {
    if (events[i].type == EV_SYN && events[i].code == SYN_DROPPED) {
      start_anew(device);
      return;
    }
    handle(device, &events[i], send);
  }
}

/* While a pen is in use the hand that holds it rests on the glass, so fingers
 * are not listened to, as libinput does it. One that never says that it left
 * must not take the touchscreen away for good. */
#define PEN_MS 1000
static bool pen_in_use(const struct server *server) {
  return server->pen_ms && now_ms() - server->pen_ms < PEN_MS;
}

static int touch_ready(int fd, uint32_t mask, void *data) {
  (void)mask;
  struct touch_device *device = data;
  struct input_event events[64];
  const ssize_t size = read(fd, events, sizeof(events));
  if (size <= 0) {
    if (size < 0 && (errno == EAGAIN || errno == EINTR))
      return 0;
    lift_all(device); /* the touchscreen was taken away */
    wl_event_source_remove(device->source);
    device->source = NULL;
    return 0;
  }
  handle_all(device, events, (size_t)size / sizeof(events[0]),
             device->server->shown && !pen_in_use(device->server));
  return 0;
}

/* A pen on the screen: a mouse that is where the tip is */

struct pen_device {
  struct pen shape;
  int x, y;      /* in its own units */
  bool tools[2]; /* its tip or its eraser is over the glass, or on it */
  bool dropped;
  bool keys[3]; /* the tip and its two buttons, down as the device says */
  bool held[3]; /* the mouse's buttons they hold */
  bool tip;     /* as of the last packet */
  bool ours;    /* the tip went down on Zygone's menu or keyboard ... */
  bool menu;    /* ... and which: never the guest's */
  bool seen;    /* the mouse is where it is */
};

/* The side buttons as Android has them: a pen with one has the right one. */
static const uint32_t pen_buttons[3] = {BTN_LEFT, BTN_RIGHT, BTN_MIDDLE};

/* The eraser is a tip too: a mouse has none. */
static bool pen_near(const struct pen_device *pen) {
  return pen->tools[0] || pen->tools[1];
}

static void pen_hold(struct server *server, struct pen_device *pen, int i,
                     bool down) {
  if (pen->held[i] != down)
    pointer_button(server, pen_buttons[i], down);
  pen->held[i] = down;
}

/* Nothing that it holds stays down, and what was under way is no tap. A tip or
 * button still down counts for nothing until it is let go. */
static void pen_release(struct server *server, struct pen_device *pen) {
  if (pen->ours && pen->menu)
    menu_cancel(server);
  else if (pen->ours)
    osk_cancel(server, PEN_FINGER);
  pen->ours = pen->tip = false;
  for (int i = 0; i < 3; i++) {
    pen->keys[i] = false;
    pen_hold(server, pen, i, false);
  }
  if (pen->seen) {
    pointer_frame(server);
    pointer_hide(server);
    server->pen_ms = 0;
  }
  pen->seen = false;
}

static void end_pen_packet(struct server *server, struct pen_device *pen) {
  const bool near = pen_near(pen);
  if (!near && !pen->seen)
    return;
  if (server->events.active)
    server->events.active(server->events.data, true);
  /* Not when it was found: a phone with a pen in it may never see it used. */
  add_capabilities(server, WL_SEAT_CAPABILITY_POINTER);
  if (server->touch_device && !pen_in_use(server))
    lift_all(server->touch_device); /* the hand's, and not meant */
  server->pen_ms = now_ms();
  pen->seen = true;
  double x, y;
  from_glass(server->panel, (double)pen->x - pen->shape.x,
             pen->shape.width + 1.0, (double)pen->y - pen->shape.y,
             pen->shape.height + 1.0, &x, &y);
  const bool tip = near && pen->keys[0];
  if (tip && !pen->tip) {
    pen->menu = menu_wants(server, x, y);
    pen->ours = pen->menu || osk_wants(server, PEN_FINGER, x, y);
  }
  pen->tip = tip;
  /* What is pressed over the menu, the keyboard or the strip beside the camera
   * is not for the window behind it, nor when it is dragged off there. */
  const struct panel *panel = server->panel;
  const bool window = !pen->ours && x >= 0 && y >= 0 && x < panel->width &&
                      y < panel->height && !menu_at(server, x, y) &&
                      !osk_at(server, y);
  for (int i = pen->ours ? 1 : 0; i < 3 && !window; i++)
    pen->keys[i] &= pen->held[i];
  if (pen->ours) {
    if (pen->menu)
      menu_finger(server, tip, x, y);
    else if (!tip) /* it stays on its key wherever it moves */
      osk_lift(server, PEN_FINGER);
    pen->ours = tip;
  } else {
    server->pointer.behind = true;
    pointer_motion(server, x - server->pointer.x, y - server->pointer.y);
    for (int i = 0; i < 3; i++)
      pen_hold(server, pen, i, near && pen->keys[i]);
    pointer_frame(server);
  }
  if (!near)
    pen_release(server, pen);
}

/* The kernel only tells what changes, as with the fingers. */
static void ask_pen(int fd, struct pen_device *pen) {
  struct input_absinfo x, y;
  unsigned char keys[KEY_CNT / 8 + 1] = {0};
  if (ioctl(fd, EVIOCGABS(ABS_X), &x) == 0)
    pen->x = x.value;
  if (ioctl(fd, EVIOCGABS(ABS_Y), &y) == 0)
    pen->y = y.value;
  if (ioctl(fd, EVIOCGKEY(sizeof(keys)), keys) < 0)
    return;
  pen->tools[0] = keys[BTN_TOOL_PEN / 8] >> BTN_TOOL_PEN % 8 & 1;
  pen->tools[1] = keys[BTN_TOOL_RUBBER / 8] >> BTN_TOOL_RUBBER % 8 & 1;
}

static void pen_event(struct server *server, int fd, struct pen_device *pen,
                      const struct input_event *event) {
  if (event->type == EV_SYN && event->code == SYN_DROPPED) {
    pen_release(server, pen);
    pen->dropped = true;
  } else if (event->type == EV_SYN && event->code == SYN_REPORT) {
    if (pen->dropped)
      ask_pen(fd, pen);
    else if (server->shown)
      end_pen_packet(server, pen);
    else /* a tip that rests on the dark panel is no click when it wakes */
      memset(pen->keys, 0, sizeof(pen->keys));
    pen->dropped = false;
  } else if (pen->dropped) {
    return;
  } else if (event->type == EV_ABS && event->code == ABS_X) {
    pen->x = event->value;
  } else if (event->type == EV_ABS && event->code == ABS_Y) {
    pen->y = event->value;
  } else if (event->type == EV_KEY && event->code == BTN_TOOL_PEN) {
    pen->tools[0] = event->value;
  } else if (event->type == EV_KEY && event->code == BTN_TOOL_RUBBER) {
    pen->tools[1] = event->value;
  } else if (event->type == EV_KEY && event->code == BTN_TOUCH) {
    pen->keys[0] = event->value;
  } else if (event->type == EV_KEY && event->code == BTN_STYLUS) {
    pen->keys[1] = event->value;
  } else if (event->type == EV_KEY && event->code == BTN_STYLUS2) {
    pen->keys[2] = event->value;
  }
}

/* Keyboards, mice, touchpads and pens */

/* A worn switch bounces: one click came as two, and the second closed the menu
 * that the first had opened. libinput's way and numbers: a change is told at
 * once, and what comes within BOUNCE_MS after it only once it has held for as
 * long. Such a switch may also let go for a moment while it is held. After the
 * first time that is seen, a mouse's release waits HELD_MS. */
#define BOUNCE_MS 25
#define HELD_MS 12

struct device {
  struct server *server;
  struct wl_event_source *source;
  struct wl_list link;
  int fd, dx, dy, down, right; /* moved and scrolled, in this packet */
  struct touch_device *touch;  /* a touchpad's fingers, else NULL */
  struct pen_device *pen;      /* a pen's state, else NULL */
  struct {
    struct wl_event_source *timer; /* only a mouse's */
    uint16_t code;                 /* the one that is waited for, else 0 */
    bool down, told;               /* what it says, and what was told of it */
    bool back;                     /* down again within HELD_MS */
    bool worn;                     /* lets go while it is held */
    int64_t from;                  /* its last change, by the kernel's clock */
    int ms;                        /* how long that has to hold */
  } button;
};

static void device_free(struct device *device) {
  if (device->touch) {
    touchpad_cancel(device->touch->pad);
    touchpad_destroy(device->touch->pad);
    free(device->touch);
  }
  if (device->pen)
    pen_release(device->server, device->pen);
  free(device->pen);
  if (device->button.timer)
    wl_event_source_remove(device->button.timer);
  wl_event_source_remove(device->source);
  wl_list_remove(&device->link);
  close(device->fd);
  free(device);
}

static void device_move(struct device *device) {
  struct pointer *pointer = &device->server->pointer;
  if (device->dx || device->dy) {
    pointer->behind = false;
    pointer_motion(device->server, device->dx * pointer->speed,
                   device->dy * pointer->speed);
  }
  device->dx = device->dy = 0;
}

static void press(struct device *device, uint16_t code, bool down) {
  device->server->pointer.behind = false;
  pointer_button(device->server, code, down);
}

static void button_waits(struct device *device, int64_t from, int ms) {
  device->button.from = from;
  device->button.ms = ms;
  wl_event_source_timer_update(device->button.timer, ms);
}

/* What the button says has held. */
static void button_settles(struct device *device) {
  const uint16_t code = device->button.code;
  const bool down = device->button.down;
  if (!code || down == device->button.told) {
    device->button.code = 0;
    return;
  }
  device->button.worn |= down && device->button.back;
  device->button.told = down;
  press(device, code, down);
  pointer_frame(device->server);
  button_waits(device, device->button.from + device->button.ms, BOUNCE_MS);
}

static int button_time(void *data) {
  struct device *device = data;
  /* libwayland runs timers first, and what was said in time may still wait. */
  struct pollfd came = {.fd = device->fd, .events = POLLIN};
  if (poll(&came, 1, 0) > 0 && came.revents & POLLIN)
    wl_event_source_timer_update(device->button.timer, 1);
  else
    button_settles(device);
  return 0;
}

static void button_event(struct device *device, uint16_t code, bool down,
                         int64_t at) {
  if (!device->button.timer) { /* a keyboard's */
    press(device, code, down);
    return;
  }
  if (device->button.code == code) {
    if (device->button.down == down)
      return;
    device->button.back = down && at - device->button.from < HELD_MS;
    device->button.down = down;
    button_waits(device, at, BOUNCE_MS);
    return;
  }
  button_settles(device); /* another one's: it waits no longer */
  const bool wait = !down && device->button.worn;
  device->button.code = code;
  device->button.down = down;
  device->button.told = down != wait;
  device->button.back = false;
  if (!wait)
    press(device, code, down);
  button_waits(device, at, wait ? HELD_MS : BOUNCE_MS);
}

/* A device is gone, or missed something. Which keys were its own is not kept,
 * so all are let go, and Zygone's keyboard has to know: it showed a Ctrl as
 * locked that was up for the client. */
static void let_go(struct server *server) {
  osk_release(server);
  osk_draw(server);
  keyboard_release_all(server);
  pointer_release_all(server);
}

static void device_event(struct device *device,
                         const struct input_event *event) {
  struct server *server = device->server;
  const int64_t at =
      (int64_t)event->input_event_sec * 1000 + event->input_event_usec / 1000;
  /* By their own times: after a picture that took long to copy, many wait. A
   * clock that was set back counts as over. */
  while (device->button.code &&
         (uint64_t)(at - device->button.from) >= (uint64_t)device->button.ms)
    button_settles(device);
  if (event->type == EV_SYN && event->code == SYN_DROPPED) {
    device->button.code = 0;
    let_go(server);
  } else if (event->type == EV_SYN && event->code == SYN_REPORT) {
    device_move(device);
    if (device->down || device->right)
      pointer_wheel(server, device->down, device->right);
    device->down = device->right = 0;
    pointer_frame(server);
  } else if (event->type == EV_REL && event->code == REL_X) {
    device->dx += event->value;
  } else if (event->type == EV_REL && event->code == REL_Y) {
    device->dy += event->value;
  } else if (event->type == EV_REL && event->code == REL_WHEEL) {
    device->down -= event->value;
  } else if (event->type == EV_REL && event->code == REL_HWHEEL) {
    device->right += event->value;
  } else if (event->type == EV_KEY && event->code >= BTN_MOUSE &&
             event->code < BTN_JOYSTICK) {
    device_move(device);
    button_event(device, event->code, event->value != 0, at);
  } else if (event->type == EV_KEY && event->value != 2) {
    keyboard_key(server, event->code,
                 event->value != 0); /* 2: clients repeat */
  }
}

static int device_ready(int fd, uint32_t mask, void *data) {
  (void)mask;
  struct device *device = data;
  struct input_event events[64];
  const ssize_t size = read(fd, events, sizeof(events));
  if (size <= 0) {
    if (size < 0 && (errno == EAGAIN || errno == EINTR))
      return 0;
    let_go(device->server); /* unplugged */
    device_free(device);
    return 0;
  }
  const size_t count = (size_t)size / sizeof(events[0]);
  if (device->touch)
    handle_all(device->touch, events, count, device->server->shown);
  for (size_t i = 0; i < count && !device->touch; i++)
    if (device->pen)
      pen_event(device->server, fd, device->pen, &events[i]);
    else if (device->server->shown)
      device_event(device, &events[i]);
  return 0;
}

/* Takes the fd. */
static struct device *add_device(struct server *server, int fd) {
  struct device *device = calloc(1, sizeof(*device));
  if (device)
    device->source = wl_event_loop_add_fd(server->loop, fd, WL_EVENT_READABLE,
                                          device_ready, device);
  if (!device || !device->source) {
    free(device);
    close(fd);
    return NULL;
  }
  device->server = server;
  device->fd = fd;
  wl_list_insert(&server->devices, &device->link);
  return device;
}

bool server_add_device(struct server *server, int fd, bool keyboard,
                       bool mouse) {
  struct device *device = add_device(server, fd);
  if (!device)
    return false;
  if (mouse) /* without one it is told all at once */
    device->button.timer =
        wl_event_loop_add_timer(server->loop, button_time, device);
  add_capabilities(server, (keyboard ? WL_SEAT_CAPABILITY_KEYBOARD : 0) |
                               (mouse ? WL_SEAT_CAPABILITY_POINTER : 0));
  return true;
}

bool server_add_pad(struct server *server, int fd,
                    const struct touchpad *shape) {
  struct touch_device *touch =
      shape->width > 0 && shape->height > 0 ? calloc(1, sizeof(*touch)) : NULL;
  if (!touch) {
    close(fd);
    return false;
  }
  *touch = (struct touch_device){.server = server,
                                 .fd = fd,
                                 .pressure = shape->pressure,
                                 .pad = &touch->own,
                                 .shape = *shape};
  touch->own.on = true;
  touch->own.clickpad = shape->clickpad;
  const bool ready = touchpad_init(touch->pad, server);
  struct device *device = ready ? add_device(server, fd) : NULL;
  if (!device) {
    if (!ready)
      close(fd);
    touchpad_destroy(touch->pad);
    free(touch);
    return false;
  }
  device->touch = touch;
  touch->own.fd = fd;
  ask_device(touch);
  return true;
}

bool server_add_pen(struct server *server, int fd, const struct pen *shape) {
  struct pen_device *pen =
      shape->width > 0 && shape->height > 0 ? calloc(1, sizeof(*pen)) : NULL;
  if (!pen) {
    close(fd);
    return false;
  }
  pen->shape = *shape;
  struct device *device = add_device(server, fd);
  if (!device) {
    free(pen);
    return false;
  }
  device->pen = pen;
  ask_pen(fd, pen);
  return true;
}

void server_mouse_speed(struct server *server, int percent) {
  if (percent > 0)
    server->pointer.speed = percent / 100.0;
  if (server->menu.open)
    menu_draw(server);
}

void server_touchpad(struct server *server, bool on) {
  struct pad *pad = &server->pad;
  if (pad->on == on)
    return;
  if (server->touch_device)
    lift_all(server->touch_device); /* what is under way is the old mode's */
  if (!on)
    pointer_hide(server);
  pad->on = on;
  if (on) {
    add_capabilities(server, WL_SEAT_CAPABILITY_POINTER);
    if (!server->pointer.visible) /* by no mouse, that is */
      server->pointer.behind = true;
    pointer_motion(server, 0, 0); /* so it is seen where it is */
    pointer_frame(server);
  }
  if (server->menu.open)
    menu_draw(server);
}

void seat_drop(struct server *server) {
  seat_release_all(server);
  struct device *device, *next;
  wl_list_for_each_safe(device, next, &server->devices, link)
      device_free(device);
  struct touch_device *touch = server->touch_device;
  if (touch) {
    if (touch->source)
      wl_event_source_remove(touch->source);
    close(touch->fd);
    free(touch);
    server->touch_device = NULL;
    server->pad.fd = -1;
  }
}

/* A finger that rests on a real touchpad starts anew: its place is in pixels of
 * the old size, and the next move would leap. */
void seat_resized(struct server *server) {
  struct device *device;
  wl_list_for_each(device, &server->devices, link) if (device->touch)
      touchpad_cancel(device->touch->pad);
}

void seat_release_all(struct server *server) {
  if (server->touch_device)
    lift_all(server->touch_device);
  struct device *device;
  wl_list_for_each(device, &server->devices, link) {
    if (device->touch)
      lift_all(device->touch);
    if (device->pen)
      pen_release(server, device->pen);
    device->button.code = 0;
  }
  osk_release(server);
  keyboard_release_all(server);
  pointer_release_all(server);
}

bool server_add_touch(struct server *server, int fd, int max_x, int max_y,
                      bool pressure) {
  struct touch_device *device =
      server->touch_device ? NULL : calloc(1, sizeof(*device));
  if (!device || max_x < 1 || max_y < 1) {
    free(device);
    return false;
  }
  *device = (struct touch_device){.server = server,
                                  .fd = fd,
                                  .max_x = max_x,
                                  .max_y = max_y,
                                  .pressure = pressure,
                                  .pad = &server->pad};
  int clock = CLOCK_MONOTONIC;
  device->clocked = ioctl(fd, EVIOCSCLOCKID, &clock) == 0;
  ask_device(device); /* a finger can come down where the last one was */
  device->source = wl_event_loop_add_fd(server->loop, fd, WL_EVENT_READABLE,
                                        touch_ready, device);
  if (!device->source) {
    free(device);
    return false;
  }
  server->touch_device = device;
  server->pad.fd = fd;
  return true;
}

void seat_finish(struct server *server) {
  struct device *device, *next;
  wl_list_for_each_safe(device, next, &server->devices, link)
      device_free(device);
  if (server->touch_device && server->touch_device->source)
    wl_event_source_remove(server->touch_device->source);
  free(server->touch_device);
  if (server->keyboard.keymap >= 0)
    close(server->keyboard.keymap);
}

/* wl_seat */

static void release(struct wl_client *client, struct wl_resource *resource) {
  (void)client;
  wl_resource_destroy(resource);
}

static const struct wl_touch_interface touch_impl = {.release = release};

static void touch_gone(struct wl_resource *resource) {
  wl_list_remove(wl_resource_get_link(resource));
}

static void get_touch(struct wl_client *client, struct wl_resource *resource,
                      uint32_t id) {
  struct server *server = wl_resource_get_user_data(resource);
  struct wl_resource *touch = wl_resource_create(
      client, &wl_touch_interface, wl_resource_get_version(resource), id);
  if (!touch) {
    wl_resource_post_no_memory(resource);
    return;
  }
  wl_resource_set_implementation(touch, &touch_impl, server, touch_gone);
  wl_list_insert(&server->touches, wl_resource_get_link(touch));
}

static bool missing(struct wl_resource *seat, uint32_t capability) {
  const struct server *server = wl_resource_get_user_data(seat);
  if (server->capabilities & capability)
    return false;
  wl_resource_post_error(seat, WL_SEAT_ERROR_MISSING_CAPABILITY,
                         "there is no such device");
  return true;
}

static void get_pointer(struct wl_client *client, struct wl_resource *resource,
                        uint32_t id) {
  if (!missing(resource, WL_SEAT_CAPABILITY_POINTER))
    pointer_get(client, resource, id);
}

static void get_keyboard(struct wl_client *client, struct wl_resource *resource,
                         uint32_t id) {
  if (!missing(resource, WL_SEAT_CAPABILITY_KEYBOARD))
    keyboard_get(client, resource, id);
}

static void seat_gone(struct wl_resource *resource) {
  wl_list_remove(wl_resource_get_link(resource));
}

static const struct wl_seat_interface seat_impl = {.get_pointer = get_pointer,
                                                   .get_keyboard = get_keyboard,
                                                   .get_touch = get_touch,
                                                   .release = release};

static void seat_bind(struct wl_client *client, void *data, uint32_t version,
                      uint32_t id) {
  struct wl_resource *resource =
      wl_resource_create(client, &wl_seat_interface, (int)version, id);
  if (!resource) {
    wl_client_post_no_memory(client);
    return;
  }
  struct server *server = data;
  wl_resource_set_implementation(resource, &seat_impl, server, seat_gone);
  wl_list_insert(&server->seats, wl_resource_get_link(resource));
  if (version >= WL_SEAT_NAME_SINCE_VERSION) /* first, says the protocol */
    wl_seat_send_name(resource, "seat0");
  wl_seat_send_capabilities(resource, server->capabilities);
}

void seat_init(struct server *server) {
  /* The phone's volume keys are a keyboard, with no keyboard plugged in. */
  server->capabilities = WL_SEAT_CAPABILITY_TOUCH | WL_SEAT_CAPABILITY_KEYBOARD;
  pointer_init(server);
  keyboard_init(server);
  wl_global_create(server->display, &wl_seat_interface, 9, server, seat_bind);
}
