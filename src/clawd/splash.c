/* Copyright (C) 2026 ravindu644 <droidcasts@protonmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "splash.h"

#include "cantarell.h"

#include <math.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

/* The design is drawn for a panel 360 wide and 780 tall. u is its pixel here.
 */
#define NAME 0xf2f2f2u
#define TRACK 0x262626u
#define FILL 0xbdbdbdu
#define STATUS 0xa8a8a8u
#define HINT 0x8a8a8au
/* A line of text is as tall as Cantarell's ascent and descent, as a browser
 * lays it out. */
#define LINE ((double)(TEXT_ASCENT + TEXT_DESCENT) / TEXT_SIZE)

struct frame {
  uint32_t *pixels;
  int width, height;
  double u, top; /* top of the name, bar and status, centred together */
};

static struct frame frame(uint32_t *pixels, int width, int height) {
  const double u = fmin(width / 360.0, height / 780.0);
  return (struct frame){pixels, width, height, u,
                        height / 2.0 - (40 + 36 + 3 + 16 + 13 * LINE) * u / 2};
}

static uint8_t *unpack(const uint8_t *packed, size_t packed_size, size_t size) {
  uint8_t *out = calloc(size ? size : 1, 1);
  size_t at = 0;
  for (size_t i = 0; out && i + 1 < packed_size; i += 2)
    for (int run = packed[i]; run > 0 && at < size; run--)
      out[at++] = packed[i + 1];
  return out;
}

static uint32_t mix(uint32_t under, uint32_t over, unsigned cover) {
  uint32_t out = 0;
  for (int shift = 0; shift < 24; shift += 8) {
    const int a = (int)(under >> shift & 0xff), b = (int)(over >> shift & 0xff);
    out |= (uint32_t)(a + (b - a) * (int)cover / 255) << shift;
  }
  return out;
}

/* Which of n samples the middle of quarter i of pixel p falls on, or -1. */
static int sample(int p, int i, double from, double scale, int n) {
  const double at = (p + (i + 0.5) / 4 - from) / scale;
  return at >= 0 && at < n ? (int)at : -1;
}

/* A coverage mask, scaled by scale, its corner at x, y. Each pixel takes the
 * mean of 4x4 samples, which smooths it at any size. */
static void draw_mask(const struct frame *f, const uint8_t *mask, int width,
                      int height, double x, double y, double scale,
                      uint32_t colour) {
  const int x1 = (int)floor(x), y1 = (int)floor(y);
  const int x2 = (int)ceil(x + width * scale),
            y2 = (int)ceil(y + height * scale);
  const int xs = x1 < 0 ? 0 : x1, xe = x2 < f->width ? x2 : f->width;
  const int ys = y1 < 0 ? 0 : y1, ye = y2 < f->height ? y2 : f->height;
  if (xs >= xe || ys >= ye || width <= 0 || height <= 0 || scale <= 0)
    return;
  const bool white = colour == 0xffffffu;
  for (int cx = xs; cx < xe; cx += 256) {
    const int cw = xe - cx < 256 ? xe - cx : 256;
    int sx[256][4];
    for (int k = 0; k < cw; k++)
      for (int i = 0; i < 4; i++)
        sx[k][i] = sample(cx + k, i, x, scale, width);
    /* The four samples across, added up, of the mask's row it last read: most
     * of the 4 down are of the same row, and so are the next pixels'. */
    uint16_t across[256];
    int have = -1;
    for (int py = ys; py < ye; py++) {
      uint16_t sum[256] = {0};
      for (int j = 0; j < 4; j++) {
        const int sy = sample(py, j, y, scale, height);
        if (sy < 0)
          continue;
        const uint8_t *row = mask + (size_t)sy * (size_t)width;
        for (int k = 0; k < cw && sy != have; k++) {
          const int *s = sx[k];
          if (s[0] >= 0 && s[3] >= 0) { /* then the two between are too */
            across[k] =
                (uint16_t)(row[s[0]] + row[s[1]] + row[s[2]] + row[s[3]]);
            continue;
          }
          across[k] = 0;
          for (int i = 0; i < 4; i++)
            across[k] += s[i] < 0 ? 0 : row[s[i]];
        }
        have = sy;
        for (int k = 0; k < cw; k++)
          sum[k] += across[k];
      }
      uint32_t *dst = &f->pixels[(size_t)py * (size_t)f->width + (size_t)cx];
      for (int k = 0; k < cw; k++) {
        if (!sum[k])
          continue;
        const unsigned cov = sum[k] / 16;
        if (white && dst[k] == 0)
          dst[k] = cov | (cov << 8) | (cov << 16);
        else
          dst[k] = mix(dst[k], colour, cov);
      }
    }
  }
}

/* A set of masks of one size: all of ' ' to '~', or the menu's values. */
struct face {
  const struct glyph *glyphs;
  const uint8_t *packed;
  size_t packed_size;
  int count, size;
  const char *chars; /* NULL for ' ' to '~' */
  uint8_t *masks;    /* unpacked, once */
  size_t at[95];     /* where in masks each glyph's is */
};

static struct face text_face = {
    glyphs, text_masks, sizeof(text_masks), 95, TEXT_SIZE, NULL, NULL, {0}};
static struct face value_face = {value_glyphs,
                                 value_masks,
                                 sizeof(value_masks),
                                 sizeof(value_chars) - 1,
                                 VALUE_SIZE,
                                 value_chars,
                                 NULL,
                                 {0}};

/* Its glyph for c, or -1 if it has none. */
static int glyph_of(const struct face *face, char c) {
  if (!face->chars)
    return c >= ' ' && c <= '~' ? c - ' ' : -1;
  for (int i = 0; i < face->count; i++)
    if (face->chars[i] == c)
      return i;
  return -1;
}

/* The large masks for a line made of nothing else, drawn larger than the small
 * ones: made smaller, a mask stays sharp, and made larger it does not. And for
 * any size of a line the small ones cannot draw, such as "90\xb0". */
static struct face *face_for(const char *line, double size) {
  bool needed = false;
  for (const char *c = line; *c; c++) {
    if (glyph_of(&value_face, *c) < 0)
      return &text_face;
    needed |= glyph_of(&text_face, *c) < 0;
  }
  return size > TEXT_SIZE || needed ? &value_face : &text_face;
}

static const struct glyph *glyph_in(const struct face *face, char c) {
  const int i = glyph_of(face, c);
  return &face->glyphs[i >= 0                     ? i
                       : glyph_of(face, '?') >= 0 ? glyph_of(face, '?')
                                                  : 0];
}

/* Its width in ems. */
static double ems(const struct face *face, const char *line) {
  double advance = 0;
  for (const char *c = line; *c; c++)
    advance += glyph_in(face, *c)->advance;
  return advance / (64.0 * face->size);
}

/* One line centred on cx and middle, size pixels to the em. Made smaller if it
 * would be wider than room. */
static void text_at(const struct frame *f, double cx, double middle,
                    double size, double room, uint32_t colour,
                    const char *line) {
  struct face *face = face_for(line, size);
  if (!face->masks) {
    size_t total = 0;
    for (int i = 0; i < face->count; i++) {
      face->at[i] = total;
      total += (size_t)face->glyphs[i].width * (size_t)face->glyphs[i].height;
    }
    face->masks = unpack(face->packed, face->packed_size, total);
    if (!face->masks)
      return;
  }
  const double advance = ems(face, line);
  if (advance * size > room)
    size = room / advance;
  const double scale = size / face->size;
  const double baseline =
      middle - LINE * size / 2 + (double)TEXT_ASCENT / TEXT_SIZE * size;
  double x = cx - advance * size / 2;
  for (const char *c = line; *c; c++) {
    const struct glyph *g = glyph_in(face, *c);
    draw_mask(f, face->masks + face->at[g - face->glyphs], g->width, g->height,
              x + g->left * scale, baseline + g->top * scale, scale, colour);
    x += g->advance / 64.0 * scale;
  }
}

/* One line, centred, size pixels to the em, in a line box 13 tall whose top is
 * at top. Made smaller if it would not fit between the margins. */
static void text(const struct frame *f, double top, double size,
                 uint32_t colour, const char *line) {
  text_at(f, f->width / 2.0, top + 13 * LINE * f->u / 2, size,
          f->width - 48 * f->u, colour, line);
}

/* Its baseline is where a browser puts it. */
static void name_at(const struct frame *f, double x, double middle, double size,
                    uint32_t colour) {
  static uint8_t *name;
  if (!name)
    name = unpack(name_mask, sizeof(name_mask), NAME_WIDTH * NAME_HEIGHT);
  const double scale = size / NAME_SIZE,
               baseline = middle - LINE * size / 2 +
                          (double)TEXT_ASCENT / TEXT_SIZE * size;
  if (name)
    draw_mask(f, name, NAME_WIDTH, NAME_HEIGHT, x, baseline + NAME_TOP * scale,
              scale, colour);
}

void splash_name(uint32_t *pixels, int width, int height, double x, double y,
                 double size, uint32_t colour) {
  const struct frame f = frame(pixels, width, height);
  name_at(&f, x, y, size, colour);
}

void splash_penguin(uint32_t *pixels, int width, int height, double x, double y,
                    double size, uint32_t colour) {
  static uint8_t *penguin;
  const struct frame f = frame(pixels, width, height);
  if (!penguin)
    penguin = unpack(penguin_mask, sizeof(penguin_mask),
                     PENGUIN_WIDTH * PENGUIN_HEIGHT);
  if (penguin)
    draw_mask(&f, penguin, PENGUIN_WIDTH, PENGUIN_HEIGHT, x, y,
              size / PENGUIN_HEIGHT, colour);
}

void splash_still(uint32_t *pixels, int width, int height, const char *status) {
  const struct frame f = frame(pixels, width, height);
  for (size_t i = 0; i < (size_t)width * (size_t)height; i++)
    pixels[i] = 0;

  /* 40 to the em, on a line exactly 40 tall. */
  const double size = 40 * f.u;
  name_at(&f, (width - NAME_WIDTH * size / NAME_SIZE) / 2, f.top + size / 2,
          size, NAME);

  text(&f, f.top + (40 + 36 + 3 + 16) * f.u, 13 * f.u, STATUS, status);
  text(&f, height - (44 + 12 * LINE) * f.u, 12 * f.u, HINT,
       "Hold Volume Down to return to Android");
  int y, lines;
  splash_bar(pixels, width, height, 1, &y, &lines);
}

/* A bar with round ends, length long and thick tall, centred at x, y. */
static void capsule(const struct frame *f, double x, double y, double long_,
                    double thick, uint32_t colour) {
  const double r = thick / 2, half = long_ / 2 - r;
  if (half < 0)
    return;
  for (int py = (int)floor(y - r); py < (int)ceil(y + r); py++)
    for (int px = (int)floor(x - long_ / 2); px < (int)ceil(x + long_ / 2);
         px++) {
      if (py < 0 || py >= f->height || px < 0 || px >= f->width)
        continue;
      unsigned in = 0;
      for (int i = 0; i < 16; i++) {
        const double sx = px + (i % 4 + 0.5) / 4 - x,
                     sy = py + (i / 4 + 0.5) / 4 - y;
        const double dx = fabs(sx) > half ? fabs(sx) - half : 0;
        in += dx * dx + sy * sy <= r * r;
      }
      uint32_t *pixel = &f->pixels[(size_t)py * (size_t)f->width + (size_t)px];
      if (in)
        *pixel = mix(*pixel, colour, in * 255 / 16);
    }
}

void splash_bar(uint32_t *pixels, int width, int height, double left, int *y,
                int *lines) {
  const struct frame f = frame(pixels, width, height);
  const double thick = 3 * f.u, middle = f.top + (40 + 36 + 1.5) * f.u;
  *y = (int)floor(middle - thick / 2);
  *lines = (int)ceil(middle + thick / 2) - *y;
  if (*y < 0 || *y + *lines > height)
    return;
  memset(pixels + (size_t)*y * (size_t)width, 0,
         (size_t)*lines * (size_t)width * 4);
  capsule(&f, width / 2.0, middle, 120 * f.u, thick, TRACK);
  /* Draining from both ends: the time that is left stays in the middle. */
  capsule(&f, width / 2.0, middle,
          120 * f.u *
              (left < 0   ? 0
               : left > 1 ? 1
                          : left),
          thick, FILL);
}

double splash_text_width(double size, const char *line) {
  return ems(face_for(line, size), line) * size;
}

void splash_text(uint32_t *pixels, int width, int height, double cx,
                 double middle, double size, double room, uint32_t colour,
                 const char *line) {
  const struct frame f = frame(pixels, width, height);
  text_at(&f, cx, middle, size, room, colour, line);
}

void splash_pill(uint32_t *pixels, int width, int height, double cx, double cy,
                 double long_, double thick, uint32_t colour) {
  const struct frame f = frame(pixels, width, height);
  capsule(&f, cx, cy, long_, thick, colour);
}
