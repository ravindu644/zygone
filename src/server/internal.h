/* Copyright (C) 2026 ravindu644 <droidcasts@protonmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef ZG_SERVER_INTERNAL_H
#define ZG_SERVER_INTERNAL_H

#include "draw.h"
#include "server.h"

#include <wayland-server-core.h>
#include <wayland-server-protocol.h>

#define MAX_FINGERS 16
#define KEYS 256     /* above are buttons */
#define MAX_DEPTH 32 /* of surfaces in surfaces, and popups on popups */
#define MAX_SCALE 8
#define FENCE_MS 1000 /* a GPU that takes longer hangs */
/* Pictures that the panel has not given back yet. With the one it shows that
 * is three of a client's, and a client that has four, as wlroots and Mesa do,
 * keeps one to draw into. One less halves a 90 Hz panel: Android has three on
 * their way at that pace. */
#define MAX_LEAVING 2

struct surface;
struct data_source;
struct buffer;

/* The guest's pictures the panel has from one show(), bottom first. */
struct group {
  struct buffer *buffers[MAX_SHOWN];
  int count;
};

struct pointer {
  struct wl_list resources; /* wl_pointer */
  double x, y;              /* on the panel */
  double speed;             /* pixels for one step of the mouse */
  bool visible;             /* not while fingers are used */
  uint32_t buttons;         /* that are down, from BTN_MOUSE */
  struct surface *focus, *cursor;
  struct wl_listener focus_gone, cursor_gone;
  int focus_x, focus_y, focus_scale, hot_x, hot_y;
};

/* touchpad.c's states. */
enum tap {
  TAP_SAME, /* only in its table: stay */
  TAP_IDLE,
  TAP_ONE, /* fingers that may be a tap still */
  TAP_ONE_HELD,
  TAP_TWO,
  TAP_TWO_HELD,
  TAP_TWO_LESS_ONE, /* one of them lifted in time */
  TAP_THREE,
  TAP_THREE_HELD,
  TAP_THREE_LESS_ONE,
  TAP_THREE_LESS_TWO,
  TAP_TAPPED, /* the button is down, from here to TAP_DRAG_AGAIN */
  TAP_DRAG_OR_TAP,
  TAP_DRAG,
  TAP_DRAG_TWO,    /* with a second finger */
  TAP_DRAG_PAUSED, /* lifted at the edge */
  TAP_DRAG_AGAIN,
  TAP_DEAD, /* no tap any more, whatever these fingers do */
  TAP_STATES
};

enum motion {
  MOTION_NONE,
  MOTION_UNKNOWN,
  MOTION_HOLD,
  MOTION_MOUSE,
  MOTION_SCROLL,
  MOTION_SWIPE,
  MOTION_PINCH
};

enum gesture { GESTURE_SWIPE, GESTURE_PINCH, GESTURE_HOLD, GESTURES };

struct pad_finger {
  bool down, landed, lifted;         /* the last two in this packet */
  double x, y, dx, dy, tap_x, tap_y; /* in panel pixels */
  double from_x, from_y;             /* where it was when the motion began */
};

struct pad {
  bool on; /* the touchscreen moves the mouse */
  struct pad_finger fingers[MAX_FINGERS];
  struct wl_event_source *tap_timer, *hold_timer, *count_timer;

  enum tap tap;
  int touching;    /* fingers, as far as the taps have heard */
  uint32_t button; /* that a tap holds, or 0 */

  enum motion motion;
  int count, next_count; /* fingers in it, and what COUNT_MS will make it */
  int64_t began_ms;
  struct pad_finger *first, *second; /* the two that are followed */
  struct scroll {
    bool across, along; /* the axes it is on */
    int across_ms, along_ms;
    double x, y; /* where it goes, in mm */
    int64_t last_ms;
  } scroll;
  struct pinch {
    double distance, angle, x, y, began; /* began: the distance then */
  } pinch;

  int most; /* fingers at once in this touch, for the tap of four */
  bool no_tap;
  int64_t most_ms; /* when its first finger landed */
};

struct keyboard {
  struct wl_list resources; /* wl_keyboard */
  uint32_t down[KEYS / 32], locked;
  struct surface *focus;
  struct wl_listener focus_gone;
};

struct osk_key;
/* Zygone's own keyboard, osk.c's. */
struct osk {
  bool shown;
  int layer, fn_from; /* osk.c's enum, and where Fn goes back to */
  int holder;         /* the finger on a layer key, plus one: 0 for none */
  int held_from;      /* the layer before that key went down */
  bool used;          /* another key went down while it was held */
  int mods[4];        /* Shift, Ctrl, Alt, Super: off, once or locked */
  struct {
    const struct osk_key *key; /* NULL when it is on none */
    int layer, row, col;       /* where that key was */
    bool shift;                /* Shift went down for it alone */
  } fingers[MAX_FINGERS];
  struct {
    struct canvas picture; /* the keyboard with no finger on it, kept */
    int layer, mods[4];    /* what it was drawn for */
    double s;
  } base;
};

struct server {
  struct wl_display *display;
  struct wl_event_loop *loop;
  struct panel *panel;
  struct server_events events;

  struct wl_list
      toplevels; /* struct xdg_surface.link, bottom first, mapped ones only */
  struct wl_list popups; /* the same for popups */
  struct wl_list
      callbacks; /* wl_callback resources waiting for the next frame */

  bool asked, shown; /* asked for the panel, and got it */
  struct rect damage;
  bool frame_pending;
  bool sent; /* a frame went out in this refresh of the panel's */
  bool late; /* the panel's refreshes stopped coming: late() stands in */
  bool slow; /* the last copy took longer than LATE_MS */
  struct wl_event_source *vsync_source, *late_timer, *empty_timer;
  struct wl_event_source *watched;  /* server_watch()'s */
  struct wl_event_source *settings; /* the guest's control pipe */
  char setting[16];                 /* its line so far, "touchpad off" fits */
  size_t setting_used;
  bool setting_bad; /* too long, or a byte no setting has: wait for the next */
  struct wl_listener client_created;

  struct wl_list seats;   /* wl_seat resources */
  struct wl_list outputs; /* wl_output resources */
  uint32_t capabilities;  /* of the seat, they come with the devices */
  struct wl_list devices; /* struct device.link: keyboards and mice */
  struct pointer pointer;
  struct pad pad;
  struct wl_list gestures[GESTURES]; /* resources, of each kind */
  enum gesture gesture;              /* the last that began */
  struct {
    bool open;               /* the card, else only the handle shows */
    int tab;                 /* enum menu_tab, the card's */
    bool left, placed;       /* the handle's side, and whether it was put */
    int place;               /* how far down it is, of 1000 */
    bool idle;               /* faded, untouched for a while */
    int target;              /* what the finger went down on */
    int phase;               /* of a finger on the handle, menu.c's enum */
    double press_x, press_y; /* where the finger went down */
    double last_x, last_y;   /* where it is now */
    double grab_x, grab_y;   /* the handle's middle less the finger, held */
    double scroll, scroll0;  /* More's list, in u: now, and when it went down */
    bool scroll_queued;      /* scrolled() is on its way */
    /* More as last drawn whole, less the list's window onto list: a scroll
     * step only lays them out again. */
    struct canvas card, list;
    int action;     /* what act() does */
    int brightness; /* the panel's, in percent: 0 for not known */
    struct wl_event_source *idle_timer, *hold_timer;
  } menu;
  struct keyboard keyboard;
  struct osk osk;
  struct wl_list data_devices;   /* wl_data_device resources */
  struct data_source *selection; /* what a paste gets, or NULL */
  struct wl_list touches;        /* wl_touch resources */
  struct touch_device *touch_device;

  int format_table;         /* for dmabuf.c, -1 if there is no GPU */
  struct wl_list gpu_users; /* struct gpu_user.link, for kgsl.c */

  /* Shown without a copy: what the panel has of the guest's, and what it had
   * before, oldest first, until it gives each group back. */
  struct group front, leaving[MAX_LEAVING];
  int leaving_count;
  struct shown places[MAX_SHOWN]; /* what the panel shows, as show() was told */
  int places_count;
  /* What the panel's GPU copies, until reading_fence says it is done. */
  struct group reading;
  int reading_fence;
  struct wl_event_source *reading_source;
  bool resend; /* the panel turned: the same pictures go again */
  struct wl_event_source *released_source;
  bool waiting;        /* for one of them, to show the next */
  bool cursor_changed; /* its picture, not its place */
  bool wants_time;     /* a commit wants to hear when it is shown */

  /* The panel's size, drawn here when a surface is blended over another, then
   * written out: render.c. NULL until needed. */
  uint32_t *blend;
  size_t blend_size; /* pixels */
};

/* Memory that a GPU draws into. */
struct dmabuf {
  int refs, fd;
  void *map;
  size_t size;
  const uint8_t *pixels;
  int width, height, stride;
  bool opaque;
  bool asked;    /* if the panel takes it */
  void *picture; /* what it made of it */
  struct panel *panel;
  /* Until the GPU that drew it has signalled its fence on the dma-buf. */
  struct wl_event_source *drawing;
  struct server *server;
};

/* A client's pixels, from attach until the surface shows something else. */
struct buffer {
  struct wl_shm_buffer *shm; /* one of these two, or a single pixel */
  struct dmabuf *dmabuf;
  uint32_t pixel;  /* ARGB, as wl_shm's */
  bool synced;     /* a dmabuf, since it was attached */
  int fence;       /* until the client's GPU is done with it, or -1 */
  int holds;       /* by the panel. It goes when they end. */
  uint64_t serial; /* none other has it */
  bool gone, release;
  bool opaque;
  struct wl_resource *resource; /* NULL once the client destroyed it */
  struct wl_listener destroyed;
  int width, height;
};

struct region {
  struct wl_array ops; /* struct region_op */
};

/* What wp_viewport asked for: a part of the buffer, in surface units and
 * 256ths of them, shown at another size. Each is -1 when not set. */
struct view {
  wl_fixed_t x, y, width, height;
  int to_width, to_height;
};
#define NO_VIEW ((struct view){-256, -256, -256, -256, -1, -1})

struct surface_state {
  bool attached; /* buffer was set, maybe to NULL */
  struct buffer *buffer;
  int scale;
  struct view view;
  struct rect damage; /* in surface coordinates */
  struct wl_list callbacks;
  struct wl_list feedbacks; /* wp_presentation_feedback, for this content */
  bool input_set, input_everywhere;
  struct region input;
};

enum role { ROLE_NONE, ROLE_SUBSURFACE, ROLE_XDG, ROLE_CURSOR };

struct surface {
  struct server *server;
  struct wl_resource *resource;
  struct surface_state pending, cached, current;
  enum role role;
  struct subsurface *sub;
  struct xdg_surface *xdg;
  struct wl_list above, below; /* struct subsurface.link, bottom first */
  int height; /* levels of surfaces in it, at most. It only grows. */
  struct wl_signal destroyed;
  struct wl_resource *viewport;   /* or NULL */
  struct wl_resource *constraint; /* a pointer lock or confinement, or NULL */
  bool damage_lies; /* its damage was once measured on something else */
};

struct subsurface {
  struct surface *surface, *parent;
  struct wl_listener parent_destroyed;
  struct wl_list link;
  int x, y, next_x, next_y;
  bool sync, has_cached;
};

struct xdg_surface {
  struct server *server;
  struct surface *surface;             /* NULL once the client destroyed it */
  struct wl_resource *resource, *role; /* role: the xdg_toplevel or xdg_popup */
  bool is_popup, configured, mapped, grabbed;
  bool active;                /* windows only: nothing is above it */
  struct xdg_surface *parent; /* popups only */
  int height; /* levels of popups on it, at most. It only grows. */
  struct wl_listener parent_destroyed;
  struct wl_list link;
  struct rect
      geometry; /* the visible part of the surface, empty when not set */
  int x, y;     /* popup: place relative to the parent's geometry */
  int scale;    /* windows only: what its size was last told in */
};

/* One surface with its place on the panel. A client counts in its own units,
 * and scale is how many of the panel's pixels one of them is. */
struct placed {
  struct surface *surface;
  int x, y, scale;
};

/* Places come from the client. Nothing real is a million units away, and so
 * their sums fit in an int. */
static inline int to_panel(int units, int scale) {
  const int far = 1 << 20;
  return (units < -far ? -far : units > far ? far : units) * scale;
}

/* The cursor is placed at its own scale. A viewport can make it a million units
 * wide, so its scale has a window's limit, or to_panel() would overflow. */
static inline int cursor_scale(const struct surface *cursor) {
  return cursor->current.scale < MAX_SCALE ? cursor->current.scale : MAX_SCALE;
}

static inline bool rect_empty(struct rect r) {
  return r.x1 >= r.x2 || r.y1 >= r.y2;
}
struct rect rect_union(struct rect a, struct rect b);
struct rect rect_intersect(struct rect a, struct rect b);
int64_t now_ms(void);

/* server.c */
void server_damage(struct server *server, struct rect area);
void server_damage_all(struct server *server);
void server_schedule_frame(struct server *server);
void server_mapped_changed(struct server *server);

/* surface.c */
void compositor_init(struct server *server);
int surface_width(const struct surface *surface);
int surface_height(const struct surface *surface);
/* Its viewport crops or stretches it. */
bool surface_viewed(const struct surface *surface);
bool surface_takes_input(const struct surface *surface, double x, double y);
/* Everything visible, bottom first. After the windows comes the cursor. The
 * array is valid until the next call. */
const struct placed *scene(struct server *server, int *count, int *windows);
/* Whether only opaque black is under placed[i], or nothing: then its alpha
 * changes nothing on the panel, whose background is black too. */
/* How many at the bottom are opaque black single pixels: placed[i] is over
 * black when i <= that. */
int black_below(const struct placed *placed, int count);
/* Nothing under the topmost surface that covers area, and is opaque or over
 * black, can be seen: that one plus one, or 0 when none covers it. */
int first_seen(const struct placed *placed, int count, int black,
               struct rect area);
void buffer_drop(struct buffer *buffer); /* ends a hold, NULL is fine */
/* The topmost that takes input there, or NULL. */
const struct placed *placed_at(struct server *server, double x, double y);

/* shell.c */
void shell_init(struct server *server);
void shell_resized(struct server *server); /* tells each window the new size */
void xdg_surface_committed(struct xdg_surface *xdg);
void xdg_surface_gone(
    struct xdg_surface *xdg); /* its wl_surface was destroyed */
void xdg_surface_place(const struct xdg_surface *xdg, int *x, int *y);
int xdg_surface_scale(const struct xdg_surface *xdg);
void popups_dismiss(struct server *server, struct wl_client *except);

/* dmabuf.c */
void dmabuf_init(struct server *server);
void dmabuf_finish(struct server *server);
/* NULL if that wl_buffer is another kind. */
struct dmabuf *dmabuf_get(struct wl_resource *buffer);
void dmabuf_unref(struct dmabuf *dmabuf);
void dmabuf_sync(const struct dmabuf *dmabuf);

/* kgsl.c */
/* Each time a client has a new GPU buffer. */
void kgsl_meet(struct server *server, struct wl_client *client);
/* For what the client gave the GPU before now. fence is -1 if that is done.
 * False if this is not known. */
bool kgsl_fence(const struct server *server, const struct wl_client *client,
                int *fence);

/* direct.c */
void direct_init(struct server *server);
void direct_finish(struct server *server);
/* False if this picture has to be copied. */
bool direct_show(struct server *server);
void direct_hide(struct server *server);

/* presentation.c */
void presentation_init(struct server *server);
/* Sends each its answer and ends it. */
void feedbacks_presented(struct server *server, struct wl_list *feedbacks,
                         bool zero_copy);
void feedbacks_discarded(struct wl_list *feedbacks);
/* Answers those of every surface that is on the panel now. */
void scene_presented(struct server *server, bool zero_copy);

/* viewporter.c */
void viewporter_init(struct server *server);
/* At a commit, with the buffer it will show. False when it ended the client. */
bool viewport_check(const struct surface *surface, const struct buffer *buffer);

/* single_pixel.c */
void single_pixel_init(struct server *server);
/* False if that wl_buffer is another kind. */
bool single_pixel_get(struct wl_resource *buffer, uint32_t *pixel);

/* constraints.c */
void constraints_init(struct server *server);

/* gestures.c: for the client under the mouse. One at a time. */
void gestures_init(struct server *server);
void gestures_begin(struct server *server, enum gesture gesture, int fingers);
/* In panel pixels, the scale since the begin, and degrees since the last. */
void gestures_update(struct server *server, double dx, double dy, double scale,
                     double turned);
void gestures_end(struct server *server, bool cancelled);

/* data.c */
void data_init(struct server *server);
/* To the client with the keyboard. */
void data_send_selection(struct server *server);

/* render.c */
void render(struct server *server, uint32_t *pixels, int stride,
            struct rect damage);
/* Only these, on nothing. pixels is width * height, and starts at x, y. */
void render_alone(const struct placed *placed, int count, uint32_t *pixels,
                  int width, int height, int x, int y);

/* pointer.c */
void pointer_init(struct server *server);
void pointer_get(struct wl_client *client, struct wl_resource *seat,
                 uint32_t id);
void pointer_motion(struct server *server, double dx, double dy);
void pointer_button(struct server *server, uint32_t button, bool down);
void pointer_wheel(struct server *server, enum wl_pointer_axis axis, int steps);
/* By fingers. 0, 0 when they lift. */
void pointer_scroll(struct server *server, double x, double y);
void pointer_frame(struct server *server);
void pointer_release_all(struct server *server);
void pointer_hide(struct server *server);

/* menu.c: Zygone's own settings, over the guest, for a finger. */
/* Draws the handle, or the menu when it is open, for the panel as it is now. */
void menu_draw(struct server *server);
/* Before the server goes. */
void menu_destroy(struct server *server);
/* A finger going down at x, y belongs to the menu, not to the guest. */
bool menu_wants(struct server *server, double x, double y);
/* A finger that the menu took moved, or lifted when down is false. */
void menu_finger(struct server *server, bool down, double x, double y);

/* osk.c: Zygone's own keyboard, docked at the bottom, for a guest with none. */
void osk_show(struct server *server, bool on);
/* For the panel as it is now, or gone when hidden. */
void osk_draw(struct server *server);
/* In the panel's pixels, 0 while hidden: the windows are this much shorter. */
int osk_height(const struct server *server);
/* A finger going down at x, y belongs to the keyboard, and pressed its key. */
bool osk_wants(struct server *server, int finger, double x, double y);
/* A finger the keyboard took lifted. */
void osk_lift(struct server *server, int finger);
/* Every key and modifier it holds goes up, and it is on its letters again. */
void osk_release(struct server *server);
/* The kept picture goes: it is hidden, or the server ends. */
void osk_forget(struct server *server);

/* keyboard.c */
void keyboard_init(struct server *server);
void keyboard_get(struct wl_client *client, struct wl_resource *seat,
                  uint32_t id);
void keyboard_focus(struct server *server, struct surface *surface);
void keyboard_key(struct server *server, uint32_t key, bool down);
void keyboard_release_all(struct server *server);

/* seat.c, output.c */
/* No touchscreen, keyboard or mouse is read any more, and what was held is
 * let go: they are Android's again. server_add_touch() brings one back. */
void seat_drop(struct server *server);
void seat_release_all(struct server *server);

/* touchpad.c */
bool touchpad_init(struct server *server);
void touchpad_destroy(struct server *server);
/* Each finger that landed, moved or lifted, in panel pixels, and then the end
 * of the packet. In plain touch too. */
void touchpad_finger(struct server *server, int slot, bool down, double x,
                     double y);
void touchpad_packet(struct server *server);
/* A finger that lifted with no packet of its own to say so. */
void touchpad_lift(struct server *server, int slot);
/* The fingers were taken away: no tap, and nothing stays pressed. */
void touchpad_cancel(struct server *server);
void seat_init(struct server *server);
void seat_finish(struct server *server);
void output_init(struct server *server);

#endif
