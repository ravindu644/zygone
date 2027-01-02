/* Copyright (C) 2026 ravindu644 <droidcasts@protonmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef ZG_SPLASH_H
#define ZG_SPLASH_H

#include <stdint.h>

/* What the panel shows while a takeover waits for its guest: pitch black, the
 * name, a bar of the time that is left, a status line, "Starting Debian 13" or
 * "Waiting for Debian 13", and the way back. pixels are XRGB, width to a
 * line. */

/* Everything but the bar. */
void splash_still(uint32_t *pixels, int width, int height, const char *status);
/* The bar, with left (1 to 0) of the time. Says which lines it drew. */
void splash_bar(uint32_t *pixels, int width, int height, double left, int *y,
                int *lines);

/* For Zygone's menu, in the same font and shapes. */
/* One line centred on cx and middle, size pixels to the em, made smaller if it
 * would be wider than room. */
void splash_text(uint32_t *pixels, int width, int height, double cx,
                 double middle, double size, double room, uint32_t colour,
                 const char *line);
/* How wide that line is at size, before room makes it smaller. */
double splash_text_width(double size, const char *line);
/* The name, its left end at x, its middle at y and size to the em, or the
 * app's penguin, its top left at x, y and size tall. */
void splash_name(uint32_t *pixels, int width, int height, double x, double y,
                 double size, uint32_t colour);
void splash_penguin(uint32_t *pixels, int width, int height, double x, double y,
                    double size, uint32_t colour);
/* A bar with round ends, long_ wide and thick tall, centred on cx and cy. */
void splash_pill(uint32_t *pixels, int width, int height, double cx, double cy,
                 double long_, double thick, uint32_t colour);

#endif
