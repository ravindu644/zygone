/* Copyright (C) 2026 ravindu644 <droidcasts@protonmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later */
/* Tells whether this phone can do it, as droidspaces check does. Reads only,
 * changes nothing. */
#include "zygone.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/utsname.h>
#include <unistd.h>

#define FIRST_API 29 /* Android 10: ASurfaceTransaction */

static int missing;

static void property(char *out, size_t size, const char *name) {
  if (RUN(out, size, "getprop", name) != 0)
    out[0] = '\0';
}

/* The API level, and "Android 12 (API 31)" in text. */
static int android(char *text, size_t size) {
  char release[32], sdk[16];
  property(release, sizeof(release), "ro.build.version.release");
  property(sdk, sizeof(sdk), "ro.build.version.sdk");
  snprintf(text, size, "Android %s (API %s)", release, sdk);
  return atoi(sdk);
}

static bool surfaceflinger(void) {
  char out[64];
  return RUN(out, sizeof(out), "pidof", "surfaceflinger") == 0;
}

static bool app_process(void) {
  return access("/system/bin/app_process", X_OK) == 0;
}

static bool service_found(const char *name) {
  char out[256];
  return RUN(out, sizeof(out), "service", "check", name) == 0 &&
         strstr(out, ": found");
}

/* What Power.java asks: isBoostSupported(INTERACTION), code 4 in IPower.aidl,
 * whose reply is "Result: Parcel(00000000 00000001 ...)", a status and a
 * boolean. A service without the boost answers 0, as the Galaxy A01's does. */
static bool touch_boost(void) {
  char out[256];
  unsigned int status = 1, supported = 0;
  const char *parcel;
  return RUN(out, sizeof(out), "service", "call",
             "android.hardware.power.IPower/default", "4", "i32", "0") == 0 &&
         (parcel = strstr(out, "Parcel(")) &&
         sscanf(parcel + 7, "%x %x", &status, &supported) == 2 && status == 0 &&
         supported == 1;
}

/* uinput_setup, which the copy of a button device needs, is in Linux 4.5. */
static bool uinput(void) {
  struct utsname u;
  int major = 0, minor = 0;
  return access("/dev/uinput", W_OK) == 0 && uname(&u) == 0 &&
         sscanf(u.release, "%d.%d", &major, &minor) == 2 &&
         (major > 4 || (major == 4 && minor >= 5));
}

static void row(bool ok, bool must, const char *name, const char *value,
                const char *without) {
  printf("  [%s%s" C_RESET "] %-30s" C_DIM "%s" C_RESET "\n",
         ok     ? C_GREEN
         : must ? C_RED
                : C_YELLOW,
         ok ? "✓" : "✗", name, ok && value ? value : "");
  if (!ok) {
    printf("      " C_DIM "%s" C_RESET "\n", without);
    missing += must;
  }
}

static void about(const char *name, const char *value) {
  printf("  %-34s%s\n", name, value); /* under the rows' values */
}

int check(void) {
  char text[256], out[256];
  struct screen_info screen;
  struct input input;
  missing = 0;
  printf("\n" C_BOLD "Zygone v" ZG_VERSION " - Checking this phone..." C_RESET
         "\n\n");

  printf(C_BOLD "[MUST HAVE]" C_RESET
                "\nZygone does not start without these:\n\n");
  const int api = android(text, sizeof(text));
  row(api >= FIRST_API, true, "Android 10 or newer", text,
      "Zygone shows its picture through ASurfaceTransaction, which came "
      "with Android 10");
  row(surfaceflinger(), true, "SurfaceFlinger", "runs",
      "Android's screen service draws everything Zygone shows");
  row(app_process(), true, "app_process", "/system/bin/app_process",
      "Zygone's screen process runs in it, as Android's system user");
  const bool sized = screen_read(&screen);
  if (sized)
    snprintf(text, sizeof(text), "%dx%d at %d Hz", screen.width, screen.height,
             screen.hz);
  row(sized, true, "Screen size", text,
      "'wm size' tells it, and it needs Android's UI running");

  printf("\n" C_BOLD "[RECOMMENDED]" C_RESET
         "\nZygone runs without these, with less:\n\n");
  const bool touch = input_open(&input, false);
  if (touch) {
    snprintf(text, sizeof(text), "up to %d,%d, %d button device(s)",
             input.max_x, input.max_y, input.key_count);
    input_close(&input);
  }
  row(touch, false, "Touchscreen and Volume Down", text,
      "Without them the guest shows with no touch: Zygone takes a touchscreen "
      "only with a Volume Down key to give it back with");
  row(api >= 31, false, "Android 12 or newer", NULL,
      "The menu's brightness while Android's UI is on, and pictures that "
      "wait for the screen");
  row(api >= 30 && touch_boost(), false, "Touch boost",
      "the power service's INTERACTION",
      "Android's CPU does not speed up under a finger: it needs Android 11, "
      "and a power service that has the boost");
  row(uinput(), false, "uinput on Linux 4.5 or newer", "/dev/uinput",
      "Without a takeover, the volume keys stay Android's and the two "
      "volumes stack");
  const char *floor = floor_found("");
  row(floor, false, "GPU floor", floor,
      "The GPU keeps its own pace, slower under a desktop: Zygone knows "
      "MediaTek's, Snapdragon's and Exynos' nodes");

  printf("\n" C_BOLD "[THIS PHONE]" C_RESET "\n\n");
  property(out, sizeof(out), "ro.product.model");
  about("Model", out);
  struct utsname u;
  about("Kernel", uname(&u) == 0 ? u.release : "unknown");
  about("Kernel side", access("/dev/dri/card0", F_OK) == 0      ? "DRM"
                       : access("/dev/graphics/fb0", F_OK) == 0 ? "framebuffer"
                                                                : "unknown");
  about("Backlight", service_found("android.hardware.light.ILights/default")
                         ? "lights HAL (AIDL)"
                         : "SurfaceFlinger or lights HAL (HIDL)");
  about("Droidspaces",
        access("/data/local/Droidspaces/bin/droidspaces", X_OK) == 0
            ? "installed"
            : "not found");
  /* What the daemon unpacked: reading only, this makes no file. */
  about("VirGL", access(PAYLOAD_VIRGL, X_OK) < 0 ? "the daemon does not run"
                 : virgl_driver(out, sizeof(out))
                     ? out
                     : "no OpenGL ES driver starts, see logcat");

  printf("\n" C_BOLD "Summary:" C_RESET "\n\n");
  if (missing)
    printf("  [" C_RED "✗" C_RESET
           "] %d required feature(s) missing - Zygone will not work\n\n",
           missing);
  else
    printf("  [" C_GREEN "✓" C_RESET "] All required features found!\n\n");
  return missing ? 1 : 0;
}

bool check_ready(bool screen) {
  char text[64];
  int lacking = 0;
  const int api = android(text, sizeof(text));
  if (api < FIRST_API) {
    cli_error("Zygone needs Android 10 or newer, and this is %s", text);
    lacking++;
  }
  if (screen && !surfaceflinger()) {
    cli_error("SurfaceFlinger, Android's screen service, is not running");
    lacking++;
  }
  if (!app_process()) {
    cli_error("/system/bin/app_process, which Zygone's screen runs in, is "
              "missing");
    lacking++;
  }
  if (lacking) {
    cli_error("Missing %d required feature(s) - cannot go on", lacking);
    fprintf(stderr, "Run 'zygone check' for a full report.\n");
  }
  return !lacking;
}
