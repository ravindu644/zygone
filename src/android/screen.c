/* Copyright (C) 2026 ravindu644 <droidcasts@protonmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "zygone.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* "Physical size: 1440x3040\nOverride size: 1080x2280": the last one is what
 * Android draws at. The display hardware scales it to the panel. */
static const char *last_number(const char *text) {
  const char *colon = strrchr(text, ':');
  return colon ? colon + 1 : "";
}

/* Two lines of 'dumpsys display' say how Android has turned the panel, which
 * modes it has, and how fast Android lets apps draw. The fastest mode at the
 * size the panel runs at, within that, is its rate: an adaptive panel idles
 * slower, at 50 on a ColorOS tablet that does 120, and a desktop told that
 * would keep to it. 0 when the lines are not there. */
static int display_info(struct screen_info *screen) {
  static char line[16384]; /* a phone with many modes has a long one */
  screen->turn = -1;       /* not known */
  if (RUN(line, sizeof(line), "sh", "-c",
          "dumpsys display | awk '/mOverrideDisplayInfo=DisplayInfo/ && !a++ "
          "|| /mDisplayModeSpecs=/ && !b++'") != 0)
    return 0;
  const char *at = strstr(line, ", rotation ");
  int rotation;
  if (at && sscanf(at, ", rotation %d", &rotation) == 1 && rotation >= 0 &&
      rotation <= 3)
    screen->turn = rotation * 90;
  int active = -1, width = 0, height = 0;
  double active_fps = 0;
  at = strstr(line, ", mode ");
  if (!at || sscanf(at, ", mode %d", &active) != 1)
    return 0;
  double fastest = 0;
  for (int pass = 0; pass < 2; pass++)
    for (at = strstr(line, "{id="); at; at = strstr(at + 1, "{id=")) {
      int id, w, h;
      double fps;
      if (sscanf(at, "{id=%d, width=%d, height=%d, fps=%lf", &id, &w, &h,
                 &fps) != 4)
        continue;
      if (pass == 0 && id == active) {
        width = w;
        height = h;
        active_fps = fps;
      } else if (pass == 1 && w == width && h == height && fps > fastest) {
        fastest = fps;
      }
    }
  /* 14 and newer: "primary=physical: (0.0 144.0) render:  (0.0 120.0)",
   * 11 to 13: "primaryRefreshRateRange=[0 120]" */
  double least, most = 0;
  at = strstr(line, "primary=physical:");
  if (at && (at = strstr(at, "render:")))
    sscanf(at, "render: (%lf %lf)", &least, &most);
  else if ((at = strstr(line, "primaryRefreshRateRange=[")))
    sscanf(at, "primaryRefreshRateRange=[%lf %lf]", &least, &most);
  if (most < 1) /* Android 10 says no limit: the rate it runs at now */
    fastest = active_fps;
  else if (most < fastest)
    fastest = most;
  return (int)(fastest + 0.5);
}

int android_turn(void) {
  struct screen_info screen = {0};
  display_info(&screen);
  return screen.turn;
}

/* Android's own rotation, held where it is while the guest is shown: turning
 * behind the guest, Android lays its apps out again and the guest stutters for
 * seconds. Put back as it was, auto-rotate on or off (thawRotation() would
 * switch it on), from this file, which a killed daemon leaves for the next. */
#define ROTATION ZG_DIR "/rotation"

static bool put_back(const char *key, const char *value) {
  return strcmp(value, "null") == 0 /* it was never set */
             ? RUN(NULL, 0, "settings", "delete", "system", key) == 0
             : RUN(NULL, 0, "settings", "put", "system", key, value) == 0;
}

void rotation_hold(int turn) {
  char was[48], auto_rotate[16], user_rotation[16], rotation[12];
  if (access(ROTATION, F_OK) == 0)
    return; /* held already */
  if (turn < 0) {
    printf("Android's rotation is not known: auto-rotate is not held\n");
    return;
  }
  if (RUN(auto_rotate, sizeof(auto_rotate), "settings", "get", "system",
          "accelerometer_rotation") != 0 ||
      RUN(user_rotation, sizeof(user_rotation), "settings", "get", "system",
          "user_rotation") != 0 ||
      !*auto_rotate || !*user_rotation) {
    fprintf(stderr, "Android's rotation is not held: 'settings' failed\n");
    return;
  }
  const int size =
      snprintf(was, sizeof(was), "%s %s\n", auto_rotate, user_rotation);
  if (!write_file(ROTATION, was, (size_t)size, 0600)) {
    fprintf(stderr, "Android's rotation is not held: no " ROTATION "\n");
    return;
  }
  snprintf(rotation, sizeof(rotation), "%d", turn / 90);
  /* That rotation first: with auto-rotate off, Android turns to it. */
  RUN(NULL, 0, "settings", "put", "system", "user_rotation", rotation);
  RUN(NULL, 0, "settings", "put", "system", "accelerometer_rotation", "0");
  printf("Android's rotation held at %d\n", turn);
}

bool rotation_release(void) {
  char auto_rotate[16], user_rotation[16];
  FILE *file = fopen(ROTATION, "re");
  if (!file)
    return true; /* nothing held */
  const bool read = fscanf(file, "%15s %15s", auto_rotate, user_rotation) == 2;
  fclose(file);
  if (read && (!put_back("accelerometer_rotation", auto_rotate) ||
               !put_back("user_rotation", user_rotation)))
    return false; /* Android's UI is not up: kept for later */
  unlink(ROTATION);
  if (read)
    printf("Android's rotation given back\n");
  else
    fprintf(stderr, "Android's rotation is not given back: " ROTATION
                    " could not be read\n");
  return true;
}

void rotation_release_wait(int seconds) {
  int waited = 0;
  while (!rotation_release() && waited++ < seconds)
    sleep(1);
  if (waited > seconds)
    fprintf(stderr,
            "Android's rotation is not given back yet: 'settings' did "
            "not answer in %d seconds\n",
            seconds);
}

/* The size is the panel's own way up, whichever way Android has turned it:
 * Zygone's layer is turned back to it. */
bool screen_read(struct screen_info *screen) {
  char out[256], period[64];
  int density = 0;
  memset(screen, 0, sizeof(*screen));
  if (RUN(out, sizeof(out), "wm", "size") != 0 ||
      sscanf(last_number(out), "%dx%d", &screen->width, &screen->height) != 2 ||
      screen->width < 1 || screen->height < 1) {
    fprintf(
        stderr,
        "cannot read the screen's size from 'wm size'. Is Android running?\n");
    return false;
  }
  screen->hz = display_info(screen);
  if (screen->hz < 1) {
    /* The first line is the time of one refresh in ns, at the pace now. */
    const long long ns = RUN(period, sizeof(period), "dumpsys",
                             "SurfaceFlinger", "--latency") == 0
                             ? atoll(period)
                             : 0;
    screen->hz = ns > 0 ? (int)((1000000000LL + ns / 2) / ns) : 60;
  }
  if (RUN(out, sizeof(out), "sh", "-c",
          /* The device's own line, which has the panel upright. */
          "dumpsys display | grep -m 1 'DisplayDeviceInfo{' | grep -m 1 -o "
          "'DisplayCutout{insets=Rect([0-9]*, [0-9]*'") == 0)
    sscanf(out, "DisplayCutout{insets=Rect(%*d, %d", &screen->top);
  if (screen->top < 0 || screen->top > screen->height / 4)
    screen->top = 0;
  if (RUN(out, sizeof(out), "wm", "density") == 0)
    density = atoi(last_number(out));
  if (density < 1)
    density = 160;
  /* From the density Android uses, so that a desktop picks the same scale. */
  screen->width_mm = screen->width * 254 / (density * 10);
  screen->height_mm = screen->height * 254 / (density * 10);
  return true;
}
