/* Copyright (C) 2026 ravindu644 <droidcasts@protonmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "draw.h"

#include "../clawd/splash.h"

#include <math.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

bool canvas_size(struct canvas *c, int width, int height) {
  if (c->pixels && c->width == width && c->height == height)
    return true;
  free(c->pixels);
  *c = (struct canvas){malloc((size_t)width * (size_t)height * 4), width,
                       height};
  return c->pixels != NULL;
}

uint32_t draw_colour(uint32_t rgb, double alpha) {
  const uint32_t a = (uint32_t)lround(alpha * 255);
  const uint32_t r = (rgb >> 16 & 0xff) * a / 255,
                 g = (rgb >> 8 & 0xff) * a / 255, b = (rgb & 0xff) * a / 255;
  return a << 24 | b << 16 | g << 8 | r;
}

/* fmin() and fmax() are calls on some of our compilers, for NaNs we have none
 * of. */
static inline double smaller(double a, double b) { return a < b ? a : b; }
static inline double larger(double a, double b) { return a > b ? a : b; }

/* Each channel of colour * by / 255, two at a time. For what a channel times
 * by can be, (n + 1 + n / 256) / 256 is n / 255 exactly. */
static inline uint32_t scaled(uint32_t colour, uint32_t by) {
  uint32_t even = (colour & 0xff00ff) * by, odd = (colour >> 8 & 0xff00ff) * by;
  even = (even + 0x10001 + (even >> 8 & 0xff00ff)) >> 8 & 0xff00ff;
  odd = (odd + 0x10001 + (odd >> 8 & 0xff00ff)) & 0xff00ff00;
  return even | odd;
}

static inline uint32_t over(uint32_t pixel, uint32_t colour) {
  return colour + scaled(pixel, 255 - (colour >> 24));
}

/* How much of 255 a shape covers of a pixel whose middle is d pixels outside
 * it, negative inside: its edge is smoothed with one look at each pixel instead
 * of 16. */
static inline unsigned cover_at(double d) {
  return d >= 0.5 ? 0 : d <= -0.5 ? 255 : (unsigned)((0.5 - d) * 255);
}

static inline void touch(uint32_t *pixel, uint32_t colour, double d) {
  const unsigned cover = cover_at(d);
  if (cover)
    *pixel = over(*pixel, scaled(colour, cover));
}

/* Some pixels of a row, to not among them. */
struct run {
  int from, to;
};

/* The first pixel whose middle is at x or past it, in no further than in. */
static int first_at(double x, struct run in) {
  x -= 0.5;
  if (x <= in.from)
    return in.from;
  if (x >= in.to)
    return in.to;
  const int i = (int)x;
  return i + (i < x);
}

/* The pixels in in from x1 to x2. With none it ends before it starts, so that
 * going on to its start and then to its end covers all of in. */
static struct run between(double x1, double x2, struct run in) {
  if (!(x1 <= x2))
    return (struct run){in.to, in.from};
  return (struct run){first_at(x1, in), first_at(x2, in)};
}

/* The same cover from px up to to. Says where it got. */
static int span(uint32_t *row, int px, int to, uint32_t colour,
                unsigned cover) {
  const uint32_t src = scaled(colour, cover);
  if (src >> 24 == 255)
    for (; px < to; px++)
      row[px] = src;
  else if (src)
    for (; px < to; px++)
      row[px] = over(row[px], src);
  return px > to ? px : to;
}

/* A rectangle with round corners by its middle, half its sides less the radius,
 * and the radius. A circle is one with no sides. */
struct box {
  double x, y, hx, hy, r;
};

static struct box box_of(double x, double y, double w, double h, double r) {
  return (struct box){x + w / 2, y + h / 2, w / 2 - r, h / 2 - r, r};
}

static inline double outside(const struct box *b, double x, double y) {
  const double qx = fabs(x - b->x) - b->hx, qy = fabs(y - b->y) - b->hy;
  if (qx > 0 && qy > 0)
    return sqrt(qx * qx + qy * qy) - b->r;
  return (qx > qy ? qx : qy) - b->r;
}

/* The pixels of in on the line y that are at most d outside b. */
static struct run within(const struct box *b, double y, double d,
                         struct run in) {
  const double r = b->r + d, qy = fabs(y - b->y) - b->hy;
  const double half =
      qy > r ? -1 : b->hx + (qy > 0 ? sqrt(r * r - qy * qy) : r);
  return between(b->x - half, b->x + half, in);
}

/* Whether the line y is so far from b's corners, top and bottom that within()
 * gives what it gives for the next such line. */
static bool between_corners(const struct box *b, double y) {
  return fabs(y - b->y) - b->hy <= smaller(b->r, 0) - 1;
}

/* box less hole, which may be NULL. Only pixels at an edge are measured: most
 * of a shape is a run of whole ones, or of none. */
static void fill_box(const struct canvas *c, const struct box *box,
                     const struct box *hole, uint32_t colour) {
  const double tall = box->hy + box->r + 0.5;
  const struct run rows =
      between(box->y - tall, box->y + tall, (struct run){0, c->height});
  /* On a row: what the shape touches, what has the same cover, where the hole
   * matters and where there is nothing but it. */
  struct run all = {0, 0}, same = all, near = all, gone = all;
  unsigned cover = 255;
  bool known = false;
  for (int py = rows.from; py < rows.to; py++) {
    uint32_t *row = &c->pixels[(size_t)py * (size_t)c->width];
    const double y = py + 0.5;
    const bool straight =
        between_corners(box, y) && (!hole || between_corners(hole, y));
    if (!straight || !known) {
      all = within(box, y, 0.5, (struct run){0, c->width});
      same = within(box, y, -0.5, all);
      cover = 255;
      if (same.from >= same.to) { /* along a flat edge, all as far from it */
        const double qy = fabs(y - box->y) - box->hy,
                     half = box->hx + smaller(qy, 0);
        same = between(box->x - half, box->x + half, all);
        cover = cover_at(qy - box->r);
      }
      near = gone = (struct run){all.to, all.from};
      if (hole) {
        near = within(hole, y, 0.5, all);
        gone = within(hole, y, -0.5, all);
      }
      known = straight;
    }
#define MEASURE(end)                                                           \
  for (const int to = (end); px < to; px++) {                                  \
    double d = outside(box, px + 0.5, y);                                      \
    if (px >= near.from && px < near.to)                                       \
      d = larger(d, -outside(hole, px + 0.5, y));                              \
    touch(&row[px], colour, d);                                                \
  }
    int px = all.from;
    MEASURE(same.from)
    px =
        span(row, px, same.to < near.from ? same.to : near.from, colour, cover);
    MEASURE(gone.from)
    px = px > gone.to ? px : gone.to;
    MEASURE(same.from > near.to ? same.from : near.to)
    px = span(row, px, same.to, colour, cover);
    MEASURE(all.to)
#undef MEASURE
  }
}

void draw_round_rect(const struct canvas *c, double x, double y, double w,
                     double h, double radius, uint32_t colour) {
  const struct box box = box_of(x, y, w, h, radius);
  fill_box(c, &box, NULL, colour);
}

void draw_round_frame(const struct canvas *c, double x, double y, double w,
                      double h, double radius, double width, uint32_t colour) {
  const struct box box = box_of(x, y, w, h, radius),
                   hole = box_of(x + width, y + width, w - 2 * width,
                                 h - 2 * width,
                                 radius > width ? radius - width : 0);
  fill_box(c, &box, &hole, colour);
}

void draw_circle(const struct canvas *c, double cx, double cy, double radius,
                 uint32_t colour) {
  fill_box(c, &(struct box){cx, cy, 0, 0, radius}, NULL, colour);
}

void draw_half_disc(const struct canvas *c, double cx, double cy, double radius,
                    uint32_t colour) {
  /* All below cy is the hole, its other sides too far away to matter. */
  const double far = 2 * radius + 4;
  fill_box(c, &(struct box){cx, cy, 0, 0, radius},
           &(struct box){cx, cy + far, far, far, 0}, colour);
}

void draw_ring(const struct canvas *c, double cx, double cy, double radius,
               double width, uint32_t colour) {
  if (width <= 0) { /* a line of no width was always a disc */
    draw_circle(c, cx, cy, radius, colour);
    return;
  }
  const struct box disc = {cx, cy, 0, 0, radius + width / 2},
                   hole = {cx, cy, 0, 0, radius - width / 2};
  fill_box(c, &disc, &hole, colour);
}

void draw_segment(const struct canvas *c, double x0, double y0, double x1,
                  double y1, double width, uint32_t colour) {
  const double dx = x1 - x0, dy = y1 - y0, h = width / 2;
  if (dx == 0 || dy == 0) {
    fill_box(c,
             &(struct box){(x0 + x1) / 2, (y0 + y1) / 2, fabs(dx) / 2,
                           fabs(dy) / 2, h},
             NULL, colour);
    return;
  }
  const double len2 = dx * dx + dy * dy, len = sqrt(len2);
  const struct run rows =
      between(fmin(y0, y1) - h - 0.5, fmax(y0, y1) + h + 0.5,
              (struct run){0, c->height});
  for (int py = rows.from; py < rows.to; py++) {
    uint32_t *row = &c->pixels[(size_t)py * (size_t)c->width];
    const double y = py + 0.5 - y0;
    /* What is at most half a pixel outside, then what is half a pixel inside.
     * Its left end on this row is on the circle around one point of the line,
     * and so is its right end: the point where the line's normal leads there,
     * or the end of the line next to that. */
    struct run runs[2], in = {0, c->width};
    for (int i = 0; i < 2; i++) {
      const double r = i ? h - 0.5 : h + 0.5;
      double ends[2];
      for (int side = 0; side < 2; side++) {
        const double up = (side ? r : -r) * dx * (dy > 0 ? 1 : -1) / len;
        const double t = smaller(larger((y + up) / dy, 0), 1), v = y - t * dy;
        const double reach = r > 0 ? sqrt(r * r - v * v) : NAN;
        ends[side] = x0 + t * dx + (side ? reach : -reach);
      }
      in = runs[i] = between(ends[0], ends[1], in);
    }
    for (int px = runs[0].from; px < runs[0].to; px++) {
      if (px == runs[1].from && px < runs[1].to)
        px = span(row, px, runs[1].to, colour, 255);
      if (px == runs[0].to)
        break;
      const double x = px + 0.5 - x0;
      const double t = smaller(larger((x * dx + y * dy) / len2, 0), 1);
      const double ex = x - t * dx, ey = y - t * dy;
      touch(&row[px], colour, sqrt(ex * ex + ey * ey) - h);
    }
  }
}

/* Whether the way to x, y is in the sweep from a to b. */
static inline bool in_sweep(const double a[2], const double b[2], double sweep,
                            double x, double y) {
  const bool past_a = a[0] * y - a[1] * x >= 0,
             before_b = x * b[1] - y * b[0] >= 0;
  return sweep >= 2 * M_PI ||
         (sweep > M_PI ? past_a || before_b : past_a && before_b && sweep > 0);
}

void draw_arc(const struct canvas *c, double cx, double cy, double radius,
              double start, double sweep, double width, uint32_t colour) {
  const double h = width / 2, end = start + sweep;
  const double a[] = {radius * cos(start), radius * sin(start)},
               b[] = {radius * cos(end), radius * sin(end)};
  /* No row above or below what there is of the ring. */
  const double top = in_sweep(a, b, sweep, 0, -1) ? -radius : fmin(a[1], b[1]),
               low = in_sweep(a, b, sweep, 0, 1) ? radius : fmax(a[1], b[1]);
  const struct run rows = between(cy + top - h - 0.5, cy + low + h + 0.5,
                                  (struct run){0, c->height});
  const struct box out = {cx, cy, 0, 0, radius + h},
                   hole = {cx, cy, 0, 0, radius - h};
  for (int py = rows.from; py < rows.to; py++) {
    uint32_t *row = &c->pixels[(size_t)py * (size_t)c->width];
    const struct run all =
        within(&out, py + 0.5, 0.5, (struct run){0, c->width});
    const struct run gone = within(&hole, py + 0.5, -0.5, all);
    const double y = py + 0.5 - cy;
    for (int px = all.from; px < all.to; px++) {
      if (px == gone.from && px < gone.to)
        px = gone.to;
      if (px == all.to)
        break;
      const double x = px + 0.5 - cx;
      double d;
      if (in_sweep(a, b, sweep, x, y)) {
        d = fabs(sqrt(x * x + y * y) - radius);
      } else { /* the round end that is nearer */
        const double ax = x - a[0], ay = y - a[1], bx = x - b[0], by = y - b[1];
        const double d2 = smaller(ax * ax + ay * ay, bx * bx + by * by);
        if (d2 >= (h + 0.5) * (h + 0.5))
          continue;
        d = sqrt(d2);
      }
      touch(&row[px], colour, d - h);
    }
  }
}

double draw_text_width(double size, const char *line) {
  return splash_text_width(size, line);
}

/* Lines of text as they were last drawn: how much of 255 covers each pixel. The
 * menu and the keyboard draw the same few again and again, each in its place.
 * A new one takes the place of the one not drawn for the longest. 8 MB at most,
 * and the menu and the keyboard together take less than one. */
#define KEPT_LINES 128
#define KEPT_BYTES (64 * 1024) /* of one line; a larger one is not kept */
static struct kept {
  /* x, y: the line's middle, from the top left of the picture it was in */
  double size, wide, x, y;
  int top, width, height; /* the rows of that picture with any cover */
  unsigned used;          /* when, in lines drawn; 0 for a free one */
  uint8_t *cover;         /* the line itself is after it */
} kept[KEPT_LINES];
static unsigned lines_drawn;

static size_t pixels_of(const struct kept *k) {
  return (size_t)k->width * (size_t)k->height;
}

static struct kept *find(double size, double wide, double x, double y,
                         const char *line) {
  static int last;
  /* From the last one on: a page drawn again has them in the same order. */
  for (int i = 1; i <= KEPT_LINES; i++) {
    struct kept *k = &kept[(last + i) % KEPT_LINES];
    if (k->used && k->size == size && k->wide == wide && k->x == x &&
        k->y == y && !strcmp((char *)k->cover + pixels_of(k), line)) {
      last = (int)(k - kept);
      k->used = ++lines_drawn;
      return k;
    }
  }
  return NULL;
}

/* Without the memory for it, it is only drawn anew the next time. */
static void keep(const struct kept *new, const char *line) {
  const size_t pixels = pixels_of(new), length = strlen(line) + 1;
  uint8_t *cover =
      pixels + length <= KEPT_BYTES ? malloc(pixels + length) : NULL;
  if (!cover)
    return;
  memcpy(cover, new->cover, pixels);
  memcpy(cover + pixels, line, length);
  struct kept *oldest = &kept[0];
  for (int i = 1; i < KEPT_LINES; i++)
    if (kept[i].used < oldest->used)
      oldest = &kept[i];
  free(oldest->cover);
  *oldest = *new;
  oldest->cover = cover;
  oldest->used = ++lines_drawn;
}

static bool empty(const uint32_t *row, int w) {
  uint32_t any = 0;
  for (int i = 0; i < w; i++)
    any |= row[i];
  return !any;
}

/* The font draws white on a black picture of its own, w by h, whose grey is the
 * cover. Its rows that are not empty, closely packed, in k; its memory is the
 * next line's too. False when there is none. */
static bool draw_line(struct kept *k, int w, int h, double room,
                      const char *line) {
  static uint32_t *grey;
  static size_t grey_cap;
  const size_t need = (size_t)w * (size_t)h;
  if (need > grey_cap) {
    uint32_t *grown = realloc(grey, need * 4);
    if (!grown)
      return false;
    grey = grown;
    grey_cap = need;
  }
  memset(grey, 0, need * 4);
  splash_text(grey, w, h, k->x, k->y, k->size, room, 0xffffffu, line);
  int top = 0, bottom = h;
  while (top < h && empty(&grey[(size_t)top * (size_t)w], w))
    top++;
  while (bottom > top && empty(&grey[(size_t)(bottom - 1) * (size_t)w], w))
    bottom--;
  k->top = top;
  k->width = w;
  k->height = bottom - top;
  /* Packed where it is: a byte never lands past the pixel it comes from. */
  const uint32_t *from = &grey[(size_t)top * (size_t)w];
  k->cover = (uint8_t *)grey;
  for (size_t i = 0; i < pixels_of(k); i++)
    k->cover[i] = from[i] & 0xff;
  return true;
}

void draw_text(const struct canvas *c, double cx, double cy, double size,
               double room, uint32_t colour, const char *line) {
  const double wide = fmin(draw_text_width(size, line), room);
  const int x = (int)floor(cx - wide / 2) - 2, y = (int)floor(cy - size) - 2;
  const int w = (int)ceil(wide) + 4, h = (int)ceil(2 * size) + 4;
  if (w <= 0 || h <= 0)
    return;
  struct kept drawn = {.size = size, .wide = wide, .x = cx - x, .y = cy - y};
  const struct kept *k = find(size, wide, drawn.x, drawn.y, line);
  if (!k) {
    if (!draw_line(&drawn, w, h, room, line))
      return;
    keep(&drawn, line);
    k = &drawn;
  }
  const int top = y + k->top;
  const int x1 = x < 0 ? -x : 0, y1 = top < 0 ? -top : 0;
  const int x2 = x + k->width > c->width ? c->width - x : k->width;
  const int y2 = top + k->height > c->height ? c->height - top : k->height;
  const bool solid = colour >> 24 == 255;
  for (int py = y1; py < y2; py++) {
    uint32_t *dst = &c->pixels[(size_t)(top + py) * (size_t)c->width];
    const uint8_t *cover = &k->cover[(size_t)py * (size_t)k->width];
    for (int px = x1; px < x2; px++) {
      uint64_t eight;
      if (px + 8 <= x2 && (memcpy(&eight, &cover[px], 8), !eight)) {
        px += 7; /* between letters, and inside an o */
        continue;
      }
      if (cover[px] == 255 && solid)
        dst[x + px] = colour;
      else if (cover[px])
        dst[x + px] = over(dst[x + px], scaled(colour, cover[px]));
    }
  }
}

/* The name or the penguin, size tall, in a picture as large as that needs, and
 * then over the canvas as a line of text. */
static void
mark(const struct canvas *c,
     void (*draw)(uint32_t *, int, int, double, double, double, uint32_t),
     double x, double top, double size, double down, uint32_t colour) {
  const int left = (int)floor(x), first = (int)floor(top),
            w = (int)ceil(size * 4), h = (int)ceil(size * 2);
  uint32_t *grey = w > 0 && h > 0 ? calloc((size_t)w * (size_t)h, 4) : NULL;
  if (!grey)
    return;
  draw(grey, w, h, x - left, top - first + down, size, 0xffffffu);
  for (int y = 0; y < h; y++)
    for (int i = 0; i < w; i++) {
      const unsigned cover = grey[y * w + i] & 0xff;
      if (cover && first + y >= 0 && first + y < c->height && left + i >= 0 &&
          left + i < c->width) {
        uint32_t *pixel = &c->pixels[(first + y) * c->width + left + i];
        *pixel = over(*pixel, scaled(colour, cover));
      }
    }
  free(grey);
}
void draw_name(const struct canvas *c, double x, double y, double size,
               uint32_t colour) {
  mark(c, splash_name, x, y - size, size, size, colour);
}
void draw_penguin(const struct canvas *c, double x, double y, double tall,
                  uint32_t colour) {
  mark(c, splash_penguin, x, y, tall, 0, colour);
}
