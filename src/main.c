/* Copyright (C) 2026 ravindu644 <droidcasts@protonmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "control.h"
#include "guest_files.h"
#include "zygone.h"

#include <getopt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void usage(FILE *to) {
  /* __DATE__ pads a day below 10 with a space, "Dec  3 2026": that one goes */
  fprintf(to,
          C_BOLD "Zygone v" ZG_VERSION
                 " - a phone's screen as a Wayland socket" C_RESET "\n"
                 "by " C_CYAN "ravindu644" C_RESET "\n"
                 "\n" C_BLUE "https://github.com/ravindu644/zygone" C_RESET
                 "\n" C_DIM "Built on: %.4s%s %s (%s)" C_RESET "\n\n",
          __DATE__, __DATE__ + 4 + (__DATE__[4] == ' '), __TIME__, ZG_GIT_REV);
  fprintf(
      to,
      "Usage: zygone [options] <command> [args]\n\n" C_BOLD "Commands:" C_RESET
      "\n"
      "  check                     Check whether this phone can do it, "
      "changing nothing\n"
      "  daemon                    Serve the screen: its socket and pipes go "
      "in\n"
      "                            " HOST_DIR ", and a desktop that\n"
      "                            connects is shown. The module runs it at "
      "boot\n"
      "  takeover                  Stop Android's UI and show the desktop. -n "
      "NAME:\n"
      "                            that container starts, or restarts, with "
      "the screen\n"
      "  clawd [SECONDS]           Show Clawd, the test program, 30 seconds "
      "at first\n"
      "  show [phone|monitor]      Show the desktop again after Back to "
      "Android, or\n"
      "                            move it to a monitor that is plugged in, "
      "and back\n"
      "  stop                      End the daemon, and a takeover with it\n"
      "  status                    Say whether the daemon runs, and where its "
      "log is\n"
      "  help                      Show this help\n\n" C_BOLD
      "Settings:" C_RESET "\n"
      "  mouse PERCENT             The mouse's speed, 10 to 1000, 150 at "
      "first\n"
      "  touchpad on|off           The touchscreen moves the mouse. Or tap it "
      "with four\n"
      "                            fingers\n"
      "  rotate 0|90|180|270       Turn the picture clockwise. The desktop "
      "sees "
      "a screen\n"
      "                            of that shape\n"
      "  auto-rotate on|off        The picture turns with the phone. Turned by "
      "hand, it\n"
      "                            stops that\n"
      "  orientations LIST         Those that the menu's Rotate goes to, all "
      "at first:\n"
      "                            90,270 leaves out 0 and 180\n"
      "  scale PERCENT             Show the picture larger, 50 to 300, 100 at "
      "first. Below\n"
      "                            100, smaller and sharper\n"
      "  refresh HZ                The rate a takeover holds the panel at: one "
      "that it\n"
      "                            has, the fastest that Android uses at "
      "first\n\n" C_BOLD "Options:" C_RESET "\n"
      "  -n, --name=NAME           takeover: the Droidspaces container to "
      "start\n"
      "  -f, --foreground          daemon: stay in the foreground\n"
      "  -h, --help                Show this help\n\n"
      "A container sees the screen when Zygone display is on in its "
      "Droidspaces\n"
      "settings, or when " HOST_DIR " is bound to " GUEST_DIR "\n"
      "in it. Its desktop connects to " GUEST_SOCKET ".\n"
      "One container's desktop is shown at a time.\n"
      "Back to Android in the menu, or Volume Down held for 5 seconds, ends a "
      "takeover;\nwithout one, Android shows again and the desktop waits for "
      "'zygone show'.\nSettings are kept, and a running zygone changes at "
      "once.\n");
}

/* "90,270" as the bits of the others, or -1 when it is not such a list. */
static int left_out(const char *list) {
  static const char *const names[] = {"0", "90", "180", "270"};
  int barred = TURNS_ALL;
  for (;; list++) {
    const size_t length = strcspn(list, ",");
    int i = 0;
    while (i < 4 &&
           (strlen(names[i]) != length || strncmp(list, names[i], length)))
      i++;
    if (i == 4)
      return -1;
    barred &= ~(1 << i);
    list += length;
    if (!*list)
      return barred;
  }
}

int main(int argc, char **argv) {
  static const struct option options[] = {
      {"name", required_argument, NULL, 'n'},
      {"foreground", no_argument, NULL, 'f'},
      {"help", no_argument, NULL, 'h'},
      {NULL, 0, NULL, 0},
  };
  const char *container = NULL;
  bool foreground = false;
  setvbuf(stdout, NULL, _IOLBF, 0); /* so a log keeps the order of events */
  /* We run programs by name, as root. Not with what the caller's shell had. */
  setenv("PATH",
         "/product/bin:/apex/com.android.runtime/bin:/apex/com.android.art/bin:"
         "/system_ext/bin:/system/bin:/system/xbin:/odm/bin:/vendor/bin:"
         "/vendor/xbin",
         1);
  unsetenv("LD_PRELOAD");
  unsetenv("LD_LIBRARY_PATH");
  static const char optstring[] = "n:fh";
  static const char *const commands[] = {
      "check",       "daemon", "takeover", "clawd",    "show",   "stop",
      "status",      "help",   "mouse",    "touchpad", "rotate", "orientations",
      "auto-rotate", "scale",  "refresh",  NULL};
  int option;
  opterr = 0; /* the mistakes are told below, as Droidspaces tells them */
  while ((option = getopt_long(argc, argv, optstring, options, NULL)) != -1) {
    switch (option) {
    case 'n':
      container = optarg;
      break;
    case 'f':
      foreground = true;
      break;
    case 'h':
      usage(stdout);
      return 0;
    default:
      cli_bad_option(argv, options, optstring);
      return 2;
    }
  }
  const char *command = optind < argc ? argv[optind++] : "help";
  const char *extra = optind < argc ? argv[optind++] : NULL;
  if (!cli_known_command(command, commands))
    return 2;
  const bool clawd = !strcmp(command, "clawd"),
             mouse = !strcmp(command, "mouse"),
             touchpad = !strcmp(command, "touchpad"),
             rotate = !strcmp(command, "rotate"),
             orientations = !strcmp(command, "orientations"),
             follow = !strcmp(command, "auto-rotate"),
             scale = !strcmp(command, "scale"),
             refresh = !strcmp(command, "refresh"),
             show = !strcmp(command, "show");
  if (optind < argc ||
      (extra && !clawd && !mouse && !touchpad && !rotate && !orientations &&
       !follow && !scale && !refresh && !show)) {
    cli_error("Too many arguments for '%s'. Run 'zygone help' for usage.",
              command);
    return 2;
  }
  if (container && strcmp(command, "takeover") != 0) {
    cli_error("-n names the container for takeover, and only for it");
    return 2;
  }
  if (foreground && strcmp(command, "daemon") != 0) {
    cli_error("-f is for daemon only");
    return 2;
  }
  if (!strcmp(command, "help")) {
    usage(stdout);
    return 0;
  }
  /* Each value is checked before root is, so a typo is told on any shell. */
  if (mouse &&
      !(extra && atoi(extra) >= MOUSE_LEAST && atoi(extra) <= MOUSE_MOST)) {
    cli_error("mouse needs a speed in percent, from %d to %d", MOUSE_LEAST,
              MOUSE_MOST);
    return 2;
  }
  if (touchpad && !(extra && (!strcmp(extra, "on") || !strcmp(extra, "off")))) {
    cli_error("touchpad needs on or off");
    return 2;
  }
  if (follow && !(extra && (!strcmp(extra, "on") || !strcmp(extra, "off")))) {
    cli_error("auto-rotate needs on or off");
    return 2;
  }
  if (rotate && !(extra && (!strcmp(extra, "0") || !strcmp(extra, "90") ||
                            !strcmp(extra, "180") || !strcmp(extra, "270")))) {
    cli_error("rotate needs 0, 90, 180 or 270");
    return 2;
  }
  const int barred = orientations && extra ? left_out(extra) : -1;
  if (orientations && barred < 0) {
    cli_error("orientations needs one or more of 0, 90, 180 and 270, as in "
              "90,270");
    return 2;
  }
  if (scale &&
      !(extra && atoi(extra) >= ZOOM_LEAST && atoi(extra) <= ZOOM_MOST)) {
    cli_error("scale needs a percent, from %d to %d", ZOOM_LEAST, ZOOM_MOST);
    return 2;
  }
  if (refresh &&
      !(extra && atoi(extra) >= REFRESH_LEAST && atoi(extra) <= REFRESH_MOST)) {
    cli_error("refresh needs a rate in Hz, from %d to %d", REFRESH_LEAST,
              REFRESH_MOST);
    return 2;
  }
  if (show && extra && strcmp(extra, "phone") != 0 &&
      strcmp(extra, "monitor") != 0) {
    cli_error("show takes phone or monitor, or nothing");
    return 2;
  }
  if (clawd && extra && atoi(extra) < 1) {
    cli_error("clawd's seconds must be a number, 1 or more");
    return 2;
  }
  if (getuid() != 0) {
    cli_error("zygone needs root");
    return 1;
  }
  /* Every command keeps something in that folder. The program itself put there,
   * by the same name, takes its place: "lock: Not a directory" otherwise. */
  struct stat dir;
  if (stat(ZG_DIR, &dir) == 0 && !S_ISDIR(dir.st_mode)) {
    cli_error(
        "%s is a file, and Zygone keeps its own folder by that name. If it "
        "is zygone itself, move it: /data/local/tmp/zygone, for one",
        ZG_DIR);
    return 1;
  }
  if (!strcmp(command, "check"))
    return check();
  if (!strcmp(command, "stop"))
    return session_stop();
  if (!strcmp(command, "status"))
    return session_status();
  if (show)
    return session_show(extra);
  if (mouse)
    return session_mouse(atoi(extra));
  if (touchpad)
    return session_touchpad(!strcmp(extra, "on"));
  if (rotate)
    return session_rotate(atoi(extra));
  if (follow)
    return session_auto_rotate(!strcmp(extra, "on"));
  if (orientations)
    return session_orientations(barred);
  if (scale)
    return session_scale(atoi(extra));
  if (refresh)
    return session_refresh(atoi(extra));
  if (!strcmp(command, "daemon"))
    return session_daemon(foreground);
  /* takeover and clawd draw now: what they cannot do without is tested */
  if (!check_ready(true))
    return 1;
  if (clawd)
    return session_clawd(extra ? atoi(extra) : 30);
  return session_takeover(container);
}
