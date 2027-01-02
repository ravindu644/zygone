/* Copyright (C) 2026 ravindu644 <droidcasts@protonmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef ZG_PANEL_H
#define ZG_PANEL_H

#include <stdbool.h>
#include <stdint.h>

struct rect {
  int x1, y1, x2, y2; /* x2 and y2 are outside */
};

/* Pictures show() takes at once. A guest may stack as many surfaces as it
 * likes: a deeper stack is copied. */
#define MAX_SHOWN 8

/* One of the guest's pictures in what show() is given, bottom first. */
struct shown {
  void *picture;    /* adopt()'s */
  uint64_t serial;  /* another for each picture the guest puts in it */
  int fence;        /* until the guest's GPU is done with it, or -1 */
  struct rect from; /* the part of the picture, in its pixels */
  struct rect to;   /* where on the panel, which it may reach past */
  bool opaque;      /* its alpha can be left out */
  bool copied; /* set by show(): its GPU drew it into a picture of its own */
};

struct canvas; /* draw.h */
/* The menu's picture: as large as the glass and in its pixels, so that no zoom
 * enlarges it. */
struct sheet {
  int width, height; /* the glass's, turned as the guest is */
  uint32_t number;   /* of what menu_canvas()'s has now, or 0 when it was not
                        asked for: the one before goes on */
  bool opaque;       /* nothing is seen through it */
  bool hidden;       /* not yet shown, only made ready */
  bool spare;        /* not shown either: it is one for later */
};

/* Where the picture goes: a SurfaceFlinger layer on a phone, a file in the
 * tests. */
struct panel {
  int width, height, hz; /* of the picture as the guest sees it: panel_view() */
  /* The glass below the camera's lines, as it is, neither turned nor zoomed. */
  struct {
    int width, height, width_mm, height_mm;
  } glass;
  /* How far the picture is turned clockwise on the glass, 0, 90, 180 or 270,
   * and how many percent larger it is shown: at 150 the guest sees a panel two
   * thirds of the glass's size. The camera's lines stay on top of the glass. */
  int turn, zoom;
  int top;    /* lines above the picture that the camera hides. The touchscreen
               * covers them. */
  int camera; /* the lines the camera sits in, whether top leaves them out or
               * the picture goes under it: panel_camera() */
  int width_mm, height_mm;
  /* Percent: the pixels of what lock() gives for the panel's own, 100 or zoom.
   * At zoom one of them is one of the glass's. */
  int density;
  /* Makes lock()'s pictures anew at that density, all of them to be drawn. If
   * it cannot, they stay as they are. NULL where they cannot be larger than the
   * panel. */
  bool (*dense)(struct panel *panel, int density);
  uint64_t gpu; /* device number of the render node, 0 if there is none */
  /* Returns the pixels, RGBA in memory order. Everything inside *damage must be
   * drawn again, and *damage may have grown. stride is in pixels. NULL when the
   * panel is gone. */
  uint32_t *(*lock)(struct panel *panel, struct rect *damage, int *stride);
  void (*post)(struct panel *panel);
  /* Asks for the panel's next refresh: vsync_fd is readable when it starts.
   * Asking twice before one comes is fine. */
  void (*vsync)(struct panel *panel);
  int vsync_fd;

  /* The rest is for GPU pictures, and NULL where the panel cannot do it. */
  /* A fence for what the GPU was given so far, by anyone. Not exact: a busy GPU
   * can get to it before it gets to older work. -1 if there is none. */
  int (*any_fence)(struct panel *panel);
  /* Makes a dma-buf of BGRX pixels something that show() takes. NULL if this
   * phone refuses it. whole: the picture starts where the memory does. */
  void *(*adopt)(struct panel *panel, int fd, bool whole, int width, int height,
                 int stride);
  void (*forget)(struct panel *panel, void *picture);
  /* Puts count pictures above what lock() draws, all on the same refresh, once
   * their fences are ready. 0 takes them away. Takes the fences if it works.
   * For each call that worked, released_fd gives one byte when what the call
   * before showed is not read any more. The ones it marks copied are read only
   * until *read signals, a fence it gives, or not at all when that is -1. */
  bool (*show)(struct panel *panel, struct shown *stack, int count, int *read);
  int released_fd;
  /* Above show()'s picture. pixels are premultiplied RGBA without padding, or
   * NULL for the same as before. No width means no cursor. density: of its
   * pixels, for one of the panel's. */
  void (*cursor)(struct panel *panel, const uint32_t *pixels, int width,
                 int height, int x, int y, double density);
  /* Above everything: Zygone's menu, or none. NULL where the panel cannot show
   * it. menu_canvas() gives what the next one is drawn on, maybe wider than it,
   * and has is the number of the sheet that is on it from before, or 0: all
   * that is different since has to be drawn. menu() has to follow. spare: to
   * draw ahead, and false when there is none for that, or no memory. */
  bool (*menu_canvas)(struct panel *panel, int width, int height, bool spare,
                      struct canvas *canvas, uint32_t *has);
  void (*menu)(struct panel *panel, const struct sheet *sheet);
  /* Above the picture, below the cursor: Zygone's keyboard. As cursor(), but
   * drawn at density pixels to the panel's one, the zoom, so a zoomed panel
   * does not enlarge it: width and height are the picture's, x and y the
   * panel's. NULL where menu is. */
  void (*keyboard)(struct panel *panel, const uint32_t *pixels, int width,
                   int height, int x, int y, double density);
  /* Above that: the handle that opens the menu. NULL where menu is. */
  void (*button)(struct panel *panel, const uint32_t *pixels, int width,
                 int height, int x, int y, double density);
  /* Above them all: the mouse's cursor over those. NULL where menu is. */
  void (*pointer)(struct panel *panel, const uint32_t *pixels, int width,
                  int height, int x, int y, double density);
};

/* A place on the panel, in pixels of density percent of it. As the glass's are
 * counted (on_glass()), and a client's (fractional-scale-v1): rounded. */
int panel_pixels(int at, int density);
/* All of the picture's pixels that show any of area, which is on the panel. */
struct rect picture_rect(const struct panel *panel, struct rect area);

/* Sets the size the guest sees from the glass, the turn and the zoom. */
void panel_view(struct panel *panel, int turn, int zoom);
/* Whether the picture goes under the camera too. The glass grows or shrinks by
 * the camera's lines; panel_view() then sets the size the guest sees. */
void panel_camera(struct panel *panel, bool under);

#endif
