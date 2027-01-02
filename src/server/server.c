/* Copyright (C) 2026 ravindu644 <droidcasts@protonmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "internal.h"
#include "menu.h"

#include <errno.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

/* No refresh for this long after asking for one: the panel stopped counting. */
#define LATE_MS 100
/* The menu's page covers all of the desktop: it is copied this seldom, for what
 * is seen when the page goes, and a tap rarely waits for a copy. */
#define UNDER_MS 100

int64_t now_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

struct rect rect_union(struct rect a, struct rect b) {
  if (rect_empty(a))
    return b;
  if (rect_empty(b))
    return a;
  return (struct rect){a.x1 < b.x1 ? a.x1 : b.x1, a.y1 < b.y1 ? a.y1 : b.y1,
                       a.x2 > b.x2 ? a.x2 : b.x2, a.y2 > b.y2 ? a.y2 : b.y2};
}

struct rect rect_intersect(struct rect a, struct rect b) {
  struct rect r = {a.x1 > b.x1 ? a.x1 : b.x1, a.y1 > b.y1 ? a.y1 : b.y1,
                   a.x2 < b.x2 ? a.x2 : b.x2, a.y2 < b.y2 ? a.y2 : b.y2};
  return rect_empty(r) ? (struct rect){0} : r;
}

/* Clients draw their next picture after this. */
static void send_callbacks(struct server *server) {
  struct wl_resource *callback, *next;
  wl_resource_for_each_safe(callback, next, &server->callbacks) {
    wl_callback_send_done(callback, (uint32_t)now_ms());
    wl_resource_destroy(callback);
  }
  wl_display_flush_clients(server->display);
}

/* Why a zoomed desktop is sharp or blurred: whether its window asked for the
 * scale. */
static void say_scale(struct server *server) {
  const struct xdg_surface *top =
      wl_container_of(server->toplevels.prev, top, link);
  const int zoom = server->panel->zoom > 100 ? server->panel->zoom : 0,
            now = top->surface->fractional ? zoom : -zoom;
  if (now == server->scale_said)
    return;
  server->scale_said = now;
  if (now)
    server_log(now > 0 ? "scale %d%%: the desktop is told, and can draw sharp"
                       : "scale %d%%: the desktop does not ask for it, so its "
                         "picture is stretched",
               zoom);
}

/* A desktop that draws the glass's own pixels is copied as it is, from the
 * first time it does. Not back and forth with what it shows: each change makes
 * our pictures again. For one that did not ask for the scale the panel
 * stretches a small picture, better than we would. say_scale() knows which it
 * is. */
static void fit_density(struct server *server) {
  struct panel *panel = server->panel;
  int count;
  const struct placed *placed = scene(server, &count, NULL);
  const int density = server->scale_said <= 0 ? 100
                      : panel->density != 100 || any_dense(placed, count)
                          ? panel->zoom
                          : 100;
  if (!panel->dense || density == panel->density ||
      density == server->density_refused)
    return;
  if (panel->dense(panel, density)) {
    server->damage = (struct rect){0, 0, panel->width, panel->height};
    return;
  }
  server->density_refused = density;
  server_log("no memory for pictures of %d%%: they stay at %d%%", density,
             panel->density);
}

static void frame(struct server *server) {
  struct panel *panel = server->panel;
  server->frame_pending = false;
  if (!server->shown)
    return;
  server->sent = true;
  panel->vsync(panel); /* refresh() takes it from there */
  wl_event_source_timer_update(server->late_timer, LATE_MS);

  /* With no window left, the last picture stays until one comes or the panel
   * goes back. */
  if ((!rect_empty(server->damage) || server->wants_time) &&
      !wl_list_empty(&server->toplevels)) {
    server->wants_time = false;
    say_scale(server);
    if (direct_show(server)) {
      if (server->waiting) {
        server->wants_time = true; /* still */
        return;
      }
      server->damage = (struct rect){0};
    } else if (menu_hides(server) && now_ms() < server->copied + UNDER_MS) {
      server->wants_time = server->frame_pending = true; /* still */
    } else {
      fit_density(server);
      /* Before the copy, so the client draws while we copy. It has to leave
       * this picture alone until we release it. This ends a client that has
       * gone, and with its window the picture to copy. */
      send_callbacks(server);
      if (wl_list_empty(&server->toplevels))
        return;
      struct rect damage =
          server->places_count
              ? (struct rect){0, 0, panel->width, panel->height}
              : server->damage;
      int stride;
      uint32_t *pixels = panel->lock(panel, &damage, &stride);
      if (!pixels) {
        server_stop(server);
        return;
      }
      server->damage = (struct rect){0};
      const int64_t start = now_ms();
      render(server, pixels, stride, damage);
      const int took = (int)(now_ms() - start);
      server->copied = start;
      if (took > LATE_MS && !server->slow)
        server_log("copying the desktop took %d ms, more than %d: frames come "
                   "slower than the panel's refreshes",
                   took, LATE_MS);
      else if (took <= LATE_MS && server->slow)
        server_log("copying the desktop is back under %d ms (%d)", LATE_MS,
                   took);
      server->slow = took > LATE_MS;
      panel->post(panel);
      scene_presented(server, false);
      direct_hide(server);
    }
  }
  send_callbacks(server);
}

/* One frame for each refresh of the panel's, and no more: a client that draws
 * when it is told to then runs at the panel's own pace, whatever that is.
 * Counting milliseconds instead gave 11 for a refresh of 11.1. The first frame
 * of a refresh goes out as it comes: holding it for the next refresh halves a
 * client that needs a little longer than one. */
static void refreshed(struct server *server) {
  server->sent = false;
  if (server->frame_pending)
    frame(server);
}

static int refresh(int fd, uint32_t mask, void *data) {
  (void)mask;
  struct server *server = data;
  char came[64];
  if (read(fd, came, sizeof(came)) <= 0)
    return 0;
  wl_event_source_timer_update(server->late_timer, 0);
  if (server->late)
    server_log("the panel's refreshes are back");
  server->late = false;
  refreshed(server);
  return 0;
}

/* The panel's clock stopped. Slow pictures are better than none. */
static int late(void *data) {
  struct server *server = data;
  /* libwayland runs timers first: a refresh that came while we drew is still
   * waiting, and refresh() takes it next. */
  struct pollfd came = {.fd = server->panel->vsync_fd, .events = POLLIN};
  if (poll(&came, 1, 0) > 0 && came.revents & POLLIN)
    return 0;
  if (!server->late)
    server_log("no refresh from the panel for %d ms: frames go out without one",
               LATE_MS);
  server->late = true;
  refreshed(server);
  return 0;
}

/* After what is being read now, so commits that come together share a frame. */
static void soon(void *data) {
  struct server *server = data;
  if (server->frame_pending && !server->sent)
    frame(server);
}

void server_schedule_frame(struct server *server) {
  if (!server->shown || server->frame_pending)
    return;
  server->frame_pending = true;
  if (!server->sent)
    wl_event_loop_add_idle(server->loop, soon, server);
}

void server_damage(struct server *server, struct rect area) {
  area = rect_intersect(
      area, (struct rect){0, 0, server->panel->width, server->panel->height});
  server->damage = rect_union(server->damage, area);
  server_schedule_frame(server);
}

void server_damage_all(struct server *server) {
  server_damage(
      server, (struct rect){0, 0, server->panel->width, server->panel->height});
}

static int empty(void *data) {
  server_stop(data);
  return 0;
}

/* A desktop that restarts connects before its first window. It gets the whole
 * grace from then on, not what the old one left of it. */
static void client_created(struct wl_listener *listener, void *data) {
  (void)data;
  struct server *server = wl_container_of(listener, server, client_created);
  if (server->asked && wl_list_empty(&server->toplevels))
    wl_event_source_timer_update(server->empty_timer, server->events.empty_ms);
}

void server_mapped_changed(struct server *server) {
  const bool visible = !wl_list_empty(&server->toplevels);
  wl_event_source_timer_update(
      server->empty_timer,
      visible || !server->asked ? 0 : server->events.empty_ms);
  if (visible && !server->asked) {
    server->asked = true;
    server->events.picture(server->events.data);
  }
  server_damage_all(server);
}

void server_empty_ms(struct server *server, int ms) {
  server->events.empty_ms = ms;
}

void server_show(struct server *server) {
  server->shown = true;
  server_damage_all(server);
  osk_draw(server);
  menu_draw(server);
}

void server_sleep(struct server *server) {
  seat_release_all(server);
  server->shown = false;
  osk_draw(server);
  menu_draw(server);
}

void server_hide(struct server *server) {
  server_sleep(server);
  seat_drop(server);
}

struct watch {
  void (*readable)(int fd, void *data);
  void *data;
};

static int watch_ready(int fd, uint32_t mask, void *data) {
  (void)mask;
  struct watch *watch = data;
  watch->readable(fd, watch->data);
  return 0;
}

void server_watch(struct server *server, int fd,
                  void (*readable)(int fd, void *data), void *data) {
  static struct watch watch; /* one is all anyone needs */
  watch = (struct watch){readable, data};
  server->watched = wl_event_loop_add_fd(server->loop, fd,
                                         WL_EVENT_READABLE | WL_EVENT_HANGUP,
                                         watch_ready, &watch);
}

struct server *server_create(int listen_fd, struct panel *panel,
                             const struct server_events *events) {
  struct server *server = calloc(1, sizeof(*server));
  if (!server)
    return NULL;
  server->panel = panel;
  server->events = *events;
  wl_list_init(&server->toplevels);
  wl_list_init(&server->popups);
  wl_list_init(&server->callbacks);
  wl_list_init(&server->touches);
  wl_list_init(&server->seats);
  wl_list_init(&server->devices);
  wl_list_init(&server->gpu_users);
  server->display = wl_display_create();
  if (!server->display) {
    free(server);
    return NULL;
  }
  server->loop = wl_display_get_event_loop(server->display);
  server->vsync_source = wl_event_loop_add_fd(
      server->loop, panel->vsync_fd, WL_EVENT_READABLE, refresh, server);
  server->late_timer = wl_event_loop_add_timer(server->loop, late, server);
  server->empty_timer = wl_event_loop_add_timer(server->loop, empty, server);
  server->undrawn_timer =
      wl_event_loop_add_timer(server->loop, direct_give_up, server);
  if (!server->vsync_source || !server->late_timer || !server->empty_timer ||
      !server->undrawn_timer || !touchpad_init(&server->pad, server) ||
      wl_display_init_shm(server->display) < 0 ||
      (listen_fd >= 0 &&
       wl_display_add_socket_fd(server->display, listen_fd) < 0)) {
    wl_display_destroy(server->display);
    free(server);
    return NULL;
  }
  /* For a client that is busy and reads nothing for a while. With libwayland's
   * 4 KiB a mouse at 1000 Hz ended a desktop that stood still for half a
   * second. KWin gives its clients as much. */
  wl_display_set_default_max_buffer_size(server->display, 1 << 20);
  server->client_created.notify = client_created;
  wl_display_add_client_created_listener(server->display,
                                         &server->client_created);
  compositor_init(server);
  shell_init(server);
  seat_init(server);
  output_init(server);
  dmabuf_init(server);
  presentation_init(server);
  viewporter_init(server);
  fractional_init(server);
  single_pixel_init(server);
  constraints_init(server);
  gestures_init(server);
  data_init(server);
  direct_init(server);
  return server;
}

bool server_add_client(struct server *server, int fd) {
  /* wl_client_create() emits client_created, as an accept on the socket does */
  if (wl_client_create(server->display, fd))
    return true;
  server_log("a client that was let in cannot be served: %s", strerror(errno));
  close(fd);
  return false;
}

void server_run(struct server *server) { wl_display_run(server->display); }

void server_stop(struct server *server) {
  wl_display_terminate(server->display);
}

void server_destroy(struct server *server) {
  server->shown = false; /* clients that go now ask for frames nobody draws */
  wl_display_destroy_clients(server->display);
  seat_finish(server);
  direct_finish(server);
  dmabuf_finish(server);
  wl_event_source_remove(server->vsync_source);
  wl_event_source_remove(server->late_timer);
  wl_event_source_remove(server->empty_timer);
  wl_event_source_remove(server->undrawn_timer);
  if (server->watched)
    wl_event_source_remove(server->watched);
  if (server->settings)
    wl_event_source_remove(server->settings);
  if (server->settings_timer)
    wl_event_source_remove(server->settings_timer);
  menu_destroy(server);
  osk_forget(server);
  touchpad_destroy(&server->pad);
  wl_display_destroy(server->display);
  free(server->blend);
  free(server);
}
