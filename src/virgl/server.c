/* Copyright (C) 2026 ravindu644 <droidcasts@protonmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later */
/* Draws for one program of a guest, on the phone's own OpenGL ES driver:
 * virglrenderer's vtest server, for a client that is open already. Zygone's
 * daemon starts one for each program, below root, and it ends with it.
 * usage: virgl-server gles|angle [check], the client as descriptor 3 */
#include <grp.h>

/* All of it is static there, and its own main loop only takes a socket. */
#include <vtest_server.c>

#include <virgl_hw.h>
#include <virtgpu_drm.h>

#ifdef __ANDROID__
#include <android/log.h>

/* What libepoxy opens: see dispatch_common.c in the Makefile. */
const char *epoxy_egl_lib = "libEGL.so", *epoxy_gles_lib = "libGLESv2.so";

/* Standard error, for logcat and not for the daemon's log: a guest decides how
 * much there is. A line that comes again and again is said once. */
static int to_logcat(void *file, const char *text, int size) {
  static char last[512];
  char line[sizeof(last)];
  (void)file;
  snprintf(line, sizeof(line), "%.*s", size, text);
  line[strcspn(line, "\n")] = '\0';
  if (*line && strcmp(line, last) != 0) {
    __android_log_print(ANDROID_LOG_WARN, "zygone", "virgl: %s", line);
    strcpy(last, line);
  }
  return size;
}
#endif

static void renderer_says(enum virgl_log_level_flags level, const char *message,
                          void *data) {
  (void)data;
  if (level >= VIRGL_LOG_LEVEL_WARNING)
    fprintf(stderr, "%.*s\n", (int)strcspn(message, "\n"), message);
}

int main(int argc, char **argv) {
  const bool check = argc > 2 && !strcmp(argv[2], "check");
  /* A program that ends while we answer it is no reason to die of a signal. */
  signal(SIGPIPE, SIG_IGN);
#ifdef __ANDROID__
  FILE *logcat = funopen(NULL, NULL, to_logcat, NULL, NULL);
  if (logcat) {
    setvbuf(logcat, NULL, _IOLBF, 0);
    stderr = logcat;
  }
  /* `zygone check` runs as root: the answer is for what serves the guest. */
  if (getuid() == 0 &&
      (setgroups(0, NULL) < 0 || setresgid(9999, 9999, 9999) < 0 ||
       setresuid(9999, 9999, 9999) < 0))
    return 1;
  if (argc > 1 && !strcmp(argv[1], "angle")) { /* Android's own: OpenGL ES drawn
                                                  with the phone's Vulkan */
    epoxy_egl_lib = "libEGL_angle.so";
    epoxy_gles_lib = "libGLESv2_angle.so";
    setenv("ANGLE_DEFAULT_PLATFORM", "vulkan", 1);
  }
#endif
  virgl_set_log_callback(renderer_says, NULL, NULL);
  list_inithead(&server.new_clients);
  list_inithead(&server.active_clients);
  list_inithead(&server.inactive_clients);
  /* A driver that does not start may end the process here: libepoxy aborts. */
  if (vtest_init_renderer(false,
                          VIRGL_RENDERER_USE_EGL |
                              VIRGL_RENDERER_USE_SURFACELESS |
                              VIRGL_RENDERER_USE_GLES,
                          NULL) != 0)
    return 1;
  if (check) {
    static union virgl_caps caps;
    virgl_renderer_fill_caps(VIRTGPU_DRM_CAPSET_VIRGL2, 2, &caps);
    printf("%.*s\n", (int)sizeof(caps.v2.renderer), caps.v2.renderer);
    return 0;
  }
  if (vtest_server_add_client(3, 3) < 0)
    return 1;
  vtest_server_activate_clients();
  while (!list_is_empty(&server.active_clients)) {
    vtest_server_wait_clients();
    vtest_server_dispatch_clients();
  }
  return 0;
}
