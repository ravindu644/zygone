/* Copyright (C) 2026 ravindu644 <droidcasts@protonmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "internal.h"

#include <math.h>

static void output_release(struct wl_client *client,
                           struct wl_resource *resource) {
  (void)client;
  wl_resource_destroy(resource);
}

static const struct wl_output_interface output_impl = {.release =
                                                           output_release};

static void output_gone(struct wl_resource *resource) {
  wl_list_remove(wl_resource_get_link(resource));
}

/* Already turned: the guest sees a panel of that size, not a turned one. */
static void describe(struct wl_resource *resource, const struct panel *panel) {
  const int version = wl_resource_get_version(resource);
  /* The size in mm is the phone's real one. Desktops pick their scale from it.
   */
  wl_output_send_geometry(resource, 0, 0, panel->width_mm, panel->height_mm,
                          WL_OUTPUT_SUBPIXEL_UNKNOWN, "Zygone", "panel",
                          WL_OUTPUT_TRANSFORM_NORMAL);
  wl_output_send_mode(resource,
                      WL_OUTPUT_MODE_CURRENT | WL_OUTPUT_MODE_PREFERRED,
                      panel->width, panel->height, panel->hz * 1000);
  if (version >= WL_OUTPUT_SCALE_SINCE_VERSION)
    wl_output_send_scale(resource, 1);
  if (version >= WL_OUTPUT_DONE_SINCE_VERSION)
    wl_output_send_done(resource);
}

static void output_bind(struct wl_client *client, void *data, uint32_t version,
                        uint32_t id) {
  const struct panel *panel = ((struct server *)data)->panel;
  struct wl_resource *resource =
      wl_resource_create(client, &wl_output_interface, (int)version, id);
  if (!resource) {
    wl_client_post_no_memory(client);
    return;
  }
  wl_resource_set_implementation(resource, &output_impl, data, output_gone);
  wl_list_insert(&((struct server *)data)->outputs,
                 wl_resource_get_link(resource));
  /* Once for each, and not when the panel turns, says the protocol. */
  if (version >= WL_OUTPUT_NAME_SINCE_VERSION)
    wl_output_send_name(resource, "ZYGONE-1");
  describe(resource, panel);
}

void output_init(struct server *server) {
  wl_list_init(&server->outputs);
  wl_global_create(server->display, &wl_output_interface, 4, server,
                   output_bind);
}

int panel_pixels(int at, int density) {
  return density == 100 ? at : (int)lround(at * (density / 100.0));
}

struct rect picture_rect(const struct panel *panel, struct rect area) {
  const int64_t density = panel->density;
  /* A surface begins at a rounded place and is stretched from there, so its
   * last pixel can be one further than its own place says. */
  const int64_t up = density == 100 ? 0 : 199;
  return rect_intersect(
      (struct rect){(int)(area.x1 * density / 100),
                    (int)(area.y1 * density / 100),
                    (int)((area.x2 * density + up) / 100),
                    (int)((area.y2 * density + up) / 100)},
      (struct rect){0, 0, panel_pixels(panel->width, panel->density),
                    panel_pixels(panel->height, panel->density)});
}

void panel_view(struct panel *panel, int turn, int zoom) {
  const bool side = turn % 180 != 0;
  panel->turn = turn;
  panel->zoom = zoom > 0 ? zoom : 100;
  panel->density = 100;
  panel->width =
      (side ? panel->glass.height : panel->glass.width) * 100 / panel->zoom;
  panel->height =
      (side ? panel->glass.width : panel->glass.height) * 100 / panel->zoom;
  /* The real size: a zoomed panel is as large as the glass. */
  panel->width_mm = side ? panel->glass.height_mm : panel->glass.width_mm;
  panel->height_mm = side ? panel->glass.width_mm : panel->glass.height_mm;
}

void panel_camera(struct panel *panel, bool under) {
  const int top = under ? 0 : panel->camera,
            height = panel->glass.height + panel->top - top;
  /* Rounded to the nearest, so going back and forth keeps the size. */
  panel->glass.height_mm =
      (panel->glass.height_mm * height + panel->glass.height / 2) /
      panel->glass.height;
  panel->glass.height = height;
  panel->top = top;
}

void server_resized(struct server *server) {
  struct wl_resource *resource;
  wl_resource_for_each(resource, &server->outputs)
      describe(resource, server->panel);
  fractional_resized(server);
  shell_resized(server);
  seat_resized(server);
  pointer_resized(server);
  /* What waits to be drawn was measured on the panel before. Kept, it can be
   * larger than the new one, and Exynos' gralloc then refuses to lock. */
  server->damage = (struct rect){0};
  server->resend = true;         /* the same pictures, turned or zoomed */
  server->cursor_changed = true; /* its size is the zoom's */
  server->density_refused = 0;
  server_damage_all(server);
  osk_draw(server); /* at the new size, turned */
  menu_draw(server);
}
