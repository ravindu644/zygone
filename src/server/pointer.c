/* Copyright (C) 2026 ravindu644 <droidcasts@protonmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later */
/* A mouse. It is not there until one is plugged in, or a pen is used. */
#include "internal.h"
#include "menu.h"

#include <linux/input-event-codes.h>

/* Every wl_pointer of the client under the mouse. */
#define FOR_EACH_POINTER(p, pointer)                                           \
  wl_resource_for_each(                                                        \
      p, &(pointer)->resources) if ((pointer)->focus &&                        \
                                    wl_resource_get_client(p) ==               \
                                        wl_resource_get_client(                \
                                            (pointer)->focus->resource))

static void damage_cursor(struct server *server) {
  const struct pointer *pointer = &server->pointer;
  if (!pointer->visible || !pointer->cursor)
    return;
  const int scale = cursor_scale(pointer->cursor);
  const int x = (int)pointer->x - to_panel(pointer->hot_x, scale),
            y = (int)pointer->y - to_panel(pointer->hot_y, scale);
  server_damage(
      server,
      (struct rect){x, y, x + to_panel(surface_width(pointer->cursor), scale),
                    y + to_panel(surface_height(pointer->cursor), scale)});
}

static void set_cursor(struct server *server, struct surface *cursor, int hot_x,
                       int hot_y) {
  struct pointer *pointer = &server->pointer;
  damage_cursor(server);
  if (pointer->cursor)
    wl_list_remove(&pointer->cursor_gone.link);
  pointer->cursor = cursor;
  pointer->hot_x = hot_x;
  pointer->hot_y = hot_y;
  if (cursor)
    wl_signal_add(&cursor->destroyed, &pointer->cursor_gone);
  server->cursor_changed = true;
  damage_cursor(server);
}

static void cursor_gone(struct wl_listener *listener, void *data) {
  (void)data;
  struct server *server =
      wl_container_of(listener, server, pointer.cursor_gone);
  set_cursor(server, NULL, 0, 0);
}

static void focus_gone(struct wl_listener *listener, void *data) {
  (void)data;
  struct pointer *pointer = wl_container_of(listener, pointer, focus_gone);
  wl_list_remove(&pointer->focus_gone.link);
  pointer->focus = NULL;
  pointer->buttons = 0;
}

/* Over Zygone's keyboard the guest's mouse is at the edge above it, where the
 * windows end. */
static double guest_y(const struct server *server) {
  const double y = server->pointer.y,
               most = server->panel->height - osk_height(server) - 1;
  return y > most ? most : y;
}

/* From the panel to the units of the surface under the mouse. */
static wl_fixed_t focus_x(const struct pointer *pointer) {
  return wl_fixed_from_double((pointer->x - pointer->focus_x) /
                              pointer->focus_scale);
}

static wl_fixed_t focus_y(const struct server *server) {
  const struct pointer *pointer = &server->pointer;
  return wl_fixed_from_double((guest_y(server) - pointer->focus_y) /
                              pointer->focus_scale);
}

static void send_enter(struct server *server, struct wl_resource *resource) {
  const struct pointer *pointer = &server->pointer;
  wl_pointer_send_enter(resource, wl_display_next_serial(server->display),
                        pointer->focus->resource, focus_x(pointer),
                        focus_y(server));
  if (wl_resource_get_version(resource) >= WL_POINTER_FRAME_SINCE_VERSION)
    wl_pointer_send_frame(resource);
}

static void set_focus(struct server *server, const struct placed *placed) {
  struct pointer *pointer = &server->pointer;
  struct surface *surface = placed ? placed->surface : NULL;
  const int x = placed ? placed->x : 0, y = placed ? placed->y : 0;
  const int scale = placed ? placed->scale : 1;
  struct wl_resource *p;
  if (surface != pointer->focus) {
    const struct wl_client *before =
        pointer->focus ? wl_resource_get_client(pointer->focus->resource)
                       : NULL;
    if (pointer->focus) {
      const uint32_t serial = wl_display_next_serial(server->display);
      FOR_EACH_POINTER(p, pointer)
      wl_pointer_send_leave(p, serial, pointer->focus->resource);
      if (!surface || wl_resource_get_client(surface->resource) != before)
        pointer_frame(server); /* its last: the next is another client's */
      wl_list_remove(&pointer->focus_gone.link);
    }
    if (!surface || wl_resource_get_client(surface->resource) != before)
      set_cursor(server, NULL, 0, 0); /* the next client brings its own */
    pointer->focus = surface;
    pointer->focus_x = x;
    pointer->focus_y = y;
    pointer->focus_scale = scale;
    if (surface) {
      wl_signal_add(&surface->destroyed, &pointer->focus_gone);
      FOR_EACH_POINTER(p, pointer) send_enter(server, p);
    }
  }
  pointer->focus_x = x;
  pointer->focus_y = y;
  pointer->focus_scale = scale;
}

static double limit(double value, int size) {
  return value < 0 ? 0 : value > size - 1 ? size - 1 : value;
}

/* Whether the menu or the keyboard gets the mouse there. Not one that the
 * touchscreen moves: a click opened the menu, whose every touch is a tap on it,
 * and so nothing moved the mouse any more. */
static bool ours_at(const struct server *server) {
  const struct pointer *pointer = &server->pointer;
  return !pointer->behind && (menu_at(server, pointer->x, pointer->y) ||
                              osk_at(server, pointer->y));
}

/* The guest hears of the mouse everywhere: one that draws its cursor into its
 * own picture left it standing where the mouse went onto Zygone's, a second
 * cursor. What is pressed there it does not hear. Zygone's own cursor is only
 * where something covers the guest's. */
void pointer_covered(struct server *server) {
  const struct pointer *pointer = &server->pointer;
  const bool was = server->menu.pointer;
  menu_pointer(server, pointer->visible && !pointer->behind &&
                           !pointer->buttons &&
                           (menu_covers(server, pointer->x, pointer->y) ||
                            osk_at(server, pointer->y)));
  if (was != (server->menu.pointer != 0))
    damage_cursor(server); /* the guest's is seen again, or no longer */
}

void pointer_motion(struct server *server, double dx, double dy) {
  struct pointer *pointer = &server->pointer;
  damage_cursor(server);
  pointer->visible = true;
  pointer->x = limit(pointer->x + dx, server->panel->width);
  /* One that cannot type on the keyboard stays above it, where it is seen. */
  pointer->y =
      limit(pointer->y + dy,
            server->panel->height - (pointer->behind ? osk_height(server) : 0));
  damage_cursor(server);
  pointer_covered(server);
  if (pointer->menu)
    menu_finger(server, true, pointer->x, pointer->y);
  /* While a button is down, all goes to where it went down. */
  if (!pointer->buttons)
    set_focus(server, placed_at(server, pointer->x, guest_y(server)));
  struct wl_resource *p;
  FOR_EACH_POINTER(p, pointer)
  wl_pointer_send_motion(p, (uint32_t)now_ms(), focus_x(pointer),
                         focus_y(server));
}

void pointer_resized(struct server *server) {
  struct pointer *pointer = &server->pointer;
  pointer->x = limit(pointer->x, server->panel->width);
  pointer->y = limit(pointer->y, server->panel->height);
  if (!pointer->visible)
    return;
  pointer_motion(server, 0, 0);
  pointer_frame(server);
}

void pointer_button(struct server *server, uint32_t button, bool down) {
  struct pointer *pointer = &server->pointer;
  const uint32_t bit = 1u << (button - BTN_MOUSE);
  if (pointer->menu || pointer->keys) { /* nobody hears of other buttons */
    if (button != BTN_LEFT || down)
      return;
    if (pointer->menu)
      menu_finger(server, false, pointer->x, pointer->y);
    else
      osk_lift(server, PEN_FINGER);
    pointer->menu = pointer->keys = false;
    pointer_motion(server, 0, 0); /* the menu may have closed */
    return;
  }
  if (down && !pointer->buttons && ours_at(server)) {
    if (button != BTN_LEFT)
      return;
    pointer->menu = menu_wants(server, pointer->x, pointer->y);
    pointer->keys =
        !pointer->menu && osk_wants(server, PEN_FINGER, pointer->x, pointer->y);
    if (pointer->menu || pointer->keys)
      return;
  }
  if (!(pointer->buttons & bit) == !down)
    return;
  if (down) {
    pointer_motion(server, 0, 0);
    popups_dismiss(server, pointer->focus ? wl_resource_get_client(
                                                pointer->focus->resource)
                                          : NULL);
  }
  if (!pointer->focus)
    return;
  pointer->buttons ^= bit;
  const uint32_t serial = wl_display_next_serial(server->display);
  struct wl_resource *p;
  FOR_EACH_POINTER(p, pointer)
  wl_pointer_send_button(p, serial, (uint32_t)now_ms(), button,
                         down ? WL_POINTER_BUTTON_STATE_PRESSED
                              : WL_POINTER_BUTTON_STATE_RELEASED);
}

void pointer_wheel(struct server *server, int down, int right) {
  const int steps[] = {[WL_POINTER_AXIS_VERTICAL_SCROLL] = down,
                       [WL_POINTER_AXIS_HORIZONTAL_SCROLL] = right};
  struct wl_resource *p;
  if (server->menu.pointer) /* over Zygone's card or keyboard */
    return;
  FOR_EACH_POINTER(p, &server->pointer) {
    const bool knows =
        wl_resource_get_version(p) >= WL_POINTER_AXIS_DISCRETE_SINCE_VERSION;
    if (knows) /* one in a frame, says the protocol */
      wl_pointer_send_axis_source(p, WL_POINTER_AXIS_SOURCE_WHEEL);
    for (uint32_t axis = 0; axis < 2; axis++) {
      if (!steps[axis])
        continue;
      if (wl_resource_get_version(p) >= WL_POINTER_AXIS_VALUE120_SINCE_VERSION)
        wl_pointer_send_axis_value120(p, axis, steps[axis] * 120);
      else if (knows)
        wl_pointer_send_axis_discrete(p, axis, steps[axis]);
      wl_pointer_send_axis(p, (uint32_t)now_ms(), axis,
                           wl_fixed_from_int(steps[axis] * 15));
    }
  }
}

void pointer_scroll(struct server *server, double x, double y) {
  struct wl_resource *p;
  if (server->menu.pointer && (x != 0 || y != 0))
    return;
  FOR_EACH_POINTER(p, &server->pointer) {
    const bool knows =
        wl_resource_get_version(p) >= WL_POINTER_AXIS_SOURCE_SINCE_VERSION;
    const uint32_t time = (uint32_t)now_ms();
    if (knows)
      wl_pointer_send_axis_source(p, WL_POINTER_AXIS_SOURCE_FINGER);
    if (y != 0)
      wl_pointer_send_axis(p, time, WL_POINTER_AXIS_VERTICAL_SCROLL,
                           wl_fixed_from_double(y));
    if (x != 0)
      wl_pointer_send_axis(p, time, WL_POINTER_AXIS_HORIZONTAL_SCROLL,
                           wl_fixed_from_double(x));
    if (knows && x == 0 && y == 0) {
      wl_pointer_send_axis_stop(p, time, WL_POINTER_AXIS_VERTICAL_SCROLL);
      wl_pointer_send_axis_stop(p, time, WL_POINTER_AXIS_HORIZONTAL_SCROLL);
    }
  }
}

void pointer_frame(struct server *server) {
  struct wl_resource *p;
  FOR_EACH_POINTER(p, &server->pointer)
  if (wl_resource_get_version(p) >= WL_POINTER_FRAME_SINCE_VERSION)
    wl_pointer_send_frame(p);
}

void pointer_release_all(struct server *server) {
  if (server->pointer.menu)
    menu_cancel(server);
  if (server->pointer.keys)
    osk_cancel(server, PEN_FINGER);
  server->pointer.menu = server->pointer.keys = false;
  menu_pointer(server, false);
  damage_cursor(server); /* the guest's is seen again */
  for (uint32_t i = 0; i < 16; i++)
    if (server->pointer.buttons >> i & 1)
      pointer_button(server, BTN_MOUSE + i, false);
  pointer_frame(server);
}

void pointer_hide(struct server *server) {
  damage_cursor(server);
  menu_pointer(server, false);
  server->pointer.visible = false;
}

/* wl_pointer */

static void request_cursor(struct wl_client *client,
                           struct wl_resource *resource, uint32_t serial,
                           struct wl_resource *surface_resource, int hot_x,
                           int hot_y) {
  (void)serial;
  struct server *server = wl_resource_get_user_data(resource);
  struct surface *surface =
      surface_resource ? wl_resource_get_user_data(surface_resource) : NULL;
  if (surface && surface->role != ROLE_NONE && surface->role != ROLE_CURSOR) {
    wl_resource_post_error(resource, WL_POINTER_ERROR_ROLE,
                           "the surface has a role");
    return;
  }
  if (surface)
    surface->role = ROLE_CURSOR;
  const struct surface *focus = server->pointer.focus;
  if (!focus || wl_resource_get_client(focus->resource) != client)
    return;
  if (hot_x < -4096 || hot_x > 4096 || hot_y < -4096 || hot_y > 4096)
    return;
  set_cursor(server, surface, hot_x, hot_y);
}

static void release(struct wl_client *client, struct wl_resource *resource) {
  (void)client;
  wl_resource_destroy(resource);
}

static const struct wl_pointer_interface pointer_impl = {
    .set_cursor = request_cursor, .release = release};

static void pointer_gone(struct wl_resource *resource) {
  wl_list_remove(wl_resource_get_link(resource));
}

void pointer_get(struct wl_client *client, struct wl_resource *seat,
                 uint32_t id) {
  struct server *server = wl_resource_get_user_data(seat);
  struct wl_resource *p = wl_resource_create(client, &wl_pointer_interface,
                                             wl_resource_get_version(seat), id);
  if (!p) {
    wl_resource_post_no_memory(seat);
    return;
  }
  wl_resource_set_implementation(p, &pointer_impl, server, pointer_gone);
  wl_list_insert(&server->pointer.resources, wl_resource_get_link(p));
  if (server->pointer.focus &&
      wl_resource_get_client(server->pointer.focus->resource) == client)
    send_enter(server, p);
}

void pointer_init(struct server *server) {
  struct pointer *pointer = &server->pointer;
  wl_list_init(&pointer->resources);
  pointer->focus_gone.notify = focus_gone;
  pointer->cursor_gone.notify = cursor_gone;
  pointer->focus_scale = 1;
  pointer->speed = 1.5; /* felt right on a 6.7 inch phone */
  pointer->x = server->panel->width / 2;
  pointer->y = server->panel->height / 2;
}
