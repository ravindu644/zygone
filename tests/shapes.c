/* Copyright (C) 2026 ravindu644 <droidcasts@protonmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later */
/* draw.c measures only the pixels at a shape's edge, and keeps the lines of
 * text it drew. Here every pixel is measured and nothing is kept, and the two
 * may differ by 1 of 255. */
#include "../src/clawd/splash.h"
#include "../src/server/draw.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SIZE 120 /* of the canvas, and shapes hang over all its edges */

static uint32_t is[SIZE * SIZE], wanted[SIZE * SIZE];
static const struct canvas canvas = {is, SIZE, SIZE};

static double between(double low, double high) {
  const double x = low + (high - low) * rand() / RAND_MAX;
  return rand() % 2 ? x : round(x * 2) / 2; /* whole and half pixels are easy
                                               to get wrong by one */
}

static uint32_t any_colour(void) {
  return draw_colour((uint32_t)rand() & 0xffffff,
                     rand() % 2 ? 1 : rand() / (double)RAND_MAX);
}

static void put(size_t i, uint32_t colour, unsigned cover) {
  const unsigned a = (colour >> 24) * cover / 255;
  uint32_t out = 0;
  for (int shift = 0; shift < 32; shift += 8)
    out |= ((colour >> shift & 0xff) * cover / 255 +
            (wanted[i] >> shift & 0xff) * (255 - a) / 255)
           << shift;
  wanted[i] = out;
}

static double round_rect(const double *s, double x, double y) {
  const double qx = fabs(x - s[0] - s[2] / 2) - s[2] / 2 + s[4],
               qy = fabs(y - s[1] - s[3] / 2) - s[3] / 2 + s[4];
  return hypot(fmax(qx, 0), fmax(qy, 0)) + fmin(fmax(qx, qy), 0) - s[4];
}

static double segment(const double *s, double x, double y) {
  const double dx = s[2] - s[0], dy = s[3] - s[1], len2 = dx * dx + dy * dy;
  const double t = len2 > 0 ? ((x - s[0]) * dx + (y - s[1]) * dy) / len2 : 0;
  const double on = fmin(fmax(t, 0), 1);
  return hypot(x - s[0] - on * dx, y - s[1] - on * dy) - s[4] / 2;
}

static double arc(const double *s, double x, double y) {
  const double dx = x - s[0], dy = y - s[1], end = s[3] + s[4];
  if (fmod(atan2(dy, dx) - s[3] + 4 * M_PI, 2 * M_PI) <= s[4])
    return fabs(hypot(dx, dy) - s[2]) - s[5] / 2;
  return fmin(hypot(dx - s[2] * cos(s[3]), dy - s[2] * sin(s[3])),
              hypot(dx - s[2] * cos(end), dy - s[2] * sin(end))) -
         s[5] / 2;
}

enum { RECT, FRAME, CIRCLE, HALF_DISC, RING, SEGMENT, ARC, KINDS };
static const char *const names[] = {
    "rectangle", "frame", "circle", "half disc", "ring", "segment", "arc"};

/* How far x, y is outside the shape: the whole of what each one is. */
static double outside(int kind, const double *s, double x, double y) {
  const double d = hypot(x - s[0], y - s[1]) - s[2];
  switch (kind) {
  case RECT:
    return round_rect(s, x, y);
  case FRAME: {
    const double w = s[5], in[] = {s[0] + w, s[1] + w, s[2] - 2 * w,
                                   s[3] - 2 * w, fmax(s[4] - w, 0)};
    return fmax(round_rect(s, x, y), -round_rect(in, x, y));
  }
  case CIRCLE:
    return d;
  case HALF_DISC:
    return fmax(d, y - s[1]);
  case RING:
    return s[3] > 0 ? fabs(d) - s[3] / 2 : d;
  case SEGMENT:
    return segment(s, x, y);
  default:
    return arc(s, x, y);
  }
}

static void draw(int kind, const double *s, uint32_t colour) {
  const struct canvas *c = &canvas;
  switch (kind) {
  case RECT:
    draw_round_rect(c, s[0], s[1], s[2], s[3], s[4], colour);
    break;
  case FRAME:
    draw_round_frame(c, s[0], s[1], s[2], s[3], s[4], s[5], colour);
    break;
  case CIRCLE:
    draw_circle(c, s[0], s[1], s[2], colour);
    break;
  case HALF_DISC:
    draw_half_disc(c, s[0], s[1], s[2], colour);
    break;
  case RING:
    draw_ring(c, s[0], s[1], s[2], s[3], colour);
    break;
  case SEGMENT:
    draw_segment(c, s[0], s[1], s[2], s[3], s[4], colour);
    break;
  case ARC:
    draw_arc(c, s[0], s[1], s[2], s[3], s[4], s[5], colour);
    break;
  }
}

static void any_shape(int kind, double s[6]) {
  s[0] = between(-30, SIZE + 30);
  s[1] = between(-30, SIZE + 30);
  s[2] = between(0, rand() % 4 ? 40 : 2 * SIZE);
  s[3] = between(0, rand() % 4 ? 40 : 2 * SIZE);
  s[4] = between(0, fmin(s[2], s[3]) / 2);
  s[5] = between(0, 8);
  if (kind == RING) {
    s[3] = between(0, 8);
  } else if (kind == SEGMENT) {
    s[2] = rand() % 4 ? between(-30, SIZE + 30) : s[0];
    s[3] = rand() % 4 ? between(-30, SIZE + 30) : s[1];
    s[4] = between(0, 12);
  } else if (kind == ARC) {
    s[3] = (rand() % 49 - 24) * M_PI / 12;
    s[4] = rand() % 25 * M_PI / 12;
  }
}

/* What the canvas has before: nothing, one colour, or noise. */
static void new_ground(void) {
  const int ground = rand() % 3;
  const uint32_t one = ground ? any_colour() : 0;
  for (int i = 0; i < SIZE * SIZE; i++)
    is[i] = wanted[i] = ground == 2 ? any_colour() : one;
}

static int compare(const char *what, const double *s) {
  for (int i = 0; i < SIZE * SIZE; i++)
    for (int shift = 0; shift < 32; shift += 8) {
      const int a = is[i] >> shift & 0xff, b = wanted[i] >> shift & 0xff;
      if (abs(a - b) > 1) {
        fprintf(stderr, "%s %g %g %g %g %g %g: %d, not %d, at %d, %d\n", what,
                s[0], s[1], s[2], s[3], s[4], s[5], a, b, i % SIZE, i / SIZE);
        return 1;
      }
    }
  return 0;
}

static int shapes(void) {
  int failed = 0;
  for (int i = 0; i < 4200 && failed < 10; i++) {
    const int kind = i % KINDS;
    const uint32_t colour = any_colour();
    double s[6];
    any_shape(kind, s);
    new_ground();
    draw(kind, s, colour);
    for (int p = 0; p < SIZE * SIZE; p++) {
      const double d =
          0.5 - outside(kind, s, p % SIZE + 0.5, (int)(p / SIZE) + 0.5);
      if (d > 0)
        put((size_t)p, colour, d >= 1 ? 255 : (unsigned)(d * 255));
    }
    failed += compare(names[kind], s);
  }
  return failed;
}

/* More lines than are kept, most of them again and again, some a pixel or a
 * part of one further on, and some smaller for want of room. The sizes are odd
 * ones: with round ones a sample can fall right between two pixels of a letter,
 * and then to either, by how far from 0 the line is. */
static int text(void) {
  static uint32_t white[3 * SIZE * 3 * SIZE];
  int failed = 0;
  for (int i = 0; i < 2400 && failed < 10; i++) {
    const int which = rand() % (i < 1200 ? 40 : 200);
    char line[16];
    snprintf(line, sizeof(line), which % 3 ? "Tab %d" : "%d%%", which);
    const double size = 11.37 + which % 7 * 13.31,
                 room = which % 5 ? 1000 : size * 1.47,
                 x = which * 7 % SIZE + rand() % 3 * 0.37,
                 y = which * 11 % SIZE + rand() % 2;
    const uint32_t colour = any_colour();
    new_ground();
    draw_text(&canvas, x, y, size, room, colour, line);
    /* Past the canvas on every side, as a line that hangs over it is the same
     * line, cut. */
    memset(white, 0, sizeof(white));
    splash_text(white, 3 * SIZE, 3 * SIZE, x + SIZE, y + SIZE, size, room,
                0xffffff, line);
    for (int p = 0; p < SIZE * SIZE; p++)
      put((size_t)p, colour,
          white[(p / SIZE + SIZE) * 3 * SIZE + p % SIZE + SIZE] & 0xff);
    failed += compare(line, (double[]){x, y, size, room, 0, 0});
  }
  return failed;
}

int main(void) { return shapes() + text() > 0; }
