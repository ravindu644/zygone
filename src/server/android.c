/* Copyright (C) 2026 ravindu644 <droidcasts@protonmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later */
/* The server inside app_process: draws into a SurfaceFlinger layer that
 * Screen.java made. */
#include "../include/control.h"
#include "layer.h"
#include "server.h"
#include "speaker.h"
#include "tilt.h"

#include <android/choreographer.h>
#include <android/log.h>
#include <android/looper.h>
#include <android/native_window_jni.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <semaphore.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "zygone", __VA_ARGS__)

void server_log(const char *format, ...) {
  va_list args;
  va_start(args, format);
  __android_log_vprint(ANDROID_LOG_INFO, "zygone", format, args);
  va_end(args);
}

struct screen {
  struct panel panel; /* first, so a panel is a screen */
  ANativeWindow *window;
  struct server *server;
  int control_fd;
  bool on_monitor;
  JNIEnv *env;
  JavaVM *vm; /* for tilt.c's thread, as env is this one's */
  jclass java;
  jmethodID show, hide, power, sleep, pin, touched, brightness, sensors, rates,
      refresh;
  int rate[RATES_MOST], rate_count; /* the panel's, known in a takeover */
  int fastest;                      /* of those Android let apps draw at */
  long long active_at, touched_at;  /* ms */
  bool follow, lit;                 /* auto-rotate is on; the guest is seen */
};

static uint32_t *lock(struct panel *panel, struct rect *damage, int *stride) {
  struct screen *screen = (struct screen *)panel;
  const int top = panel->top;
  ANativeWindow_Buffer buffer;
  /* Waits for a free buffer, so this also keeps us at the panel's pace.
   * All of it is drawn again: else Android copies the rest from the picture
   * before, and on the Galaxy M14 that costs 22 ms where drawing costs 2. */
  const int error = ANativeWindow_lock(screen->window, &buffer, NULL);
  if (error || buffer.width != panel->width ||
      buffer.height != panel->height + top) {
    LOGE("cannot draw: error %d, buffer %dx%d", error, buffer.width,
         buffer.height);
    return NULL;
  }
  uint32_t *pixels = buffer.bits;
  for (int y = 0; y < top; y++) /* next to the camera it stays black */
    for (int x = 0; x < buffer.width; x++)
      pixels[(size_t)y * (size_t)buffer.stride + (size_t)x] = 0xff000000u;
  *damage = (struct rect){0, 0, panel->width, panel->height};
  *stride = buffer.stride;
  return pixels + (size_t)top * (size_t)buffer.stride;
}

static void post(struct panel *panel) {
  ANativeWindow_unlockAndPost(((struct screen *)panel)->window);
}

/* Never waits: zygone may be waiting for us to read, and with both waiting
 * nobody would hear Volume Down or `zygone stop` again. The kernel holds some
 * 200 KB, 270 messages. While zygone is busy ACTIVE gets a little of that, and
 * a guest that floods us with settings a third, so that the picture and "Back
 * to Android", which come once, always find room. */
static bool tell(const struct screen *screen, struct screen_message message) {
  const int most = message.type == SCREEN_ACTIVE    ? 16384
                   : message.type == SCREEN_SETTING ? 65536
                                                    : INT_MAX;
  int waiting = 0;
  if (ioctl(screen->control_fd, TIOCOUTQ, &waiting) == 0 && waiting > most)
    return false;
  return send(screen->control_fd, &message, sizeof(message),
              MSG_NOSIGNAL | MSG_DONTWAIT) == (ssize_t)sizeof(message);
}

static void picture(void *data) {
  const struct screen *screen = data;
  if (!tell(screen, (struct screen_message){.type = SCREEN_PICTURE}))
    server_stop(screen->server);
}

static void gpu_user(void *data, int pid) {
  tell(data, (struct screen_message){.type = SCREEN_GPU, .pid = pid});
}

/* Sets the panel's brightness in percent, or with 0 only reads it, and tells
 * the menu. Java answers 0 when it cannot, and the visit goes on. */
static void brightness(struct screen *screen, int percent) {
  JNIEnv *env = screen->env;
  const jint now = (*env)->CallStaticIntMethod(env, screen->java,
                                               screen->brightness, percent);
  if ((*env)->ExceptionCheck(env)) {
    (*env)->ExceptionDescribe(env);
    (*env)->ExceptionClear(env);
    return;
  }
  server_brightness(screen->server, now);
}

static bool has_rate(const struct screen *screen, int hz) {
  for (int i = 0; i < screen->rate_count; i++)
    if (screen->rate[i] == hz)
      return true;
  return false;
}

/* zygone keeps it, as its commands would, and sends it back like those. */
static void setting(void *data, int kind, int value) {
  struct screen *screen = data;
  if (kind == CONTROL_BRIGHTNESS) { /* Android keeps it, or nobody needs to */
    brightness(screen, value);
    return;
  }
  /* Or it would be kept in place of one that the panel has. */
  if (kind == CONTROL_REFRESH && !has_rate(screen, value)) {
    server_log(screen->rate_count ? "the panel has no %d Hz: not kept"
                                  : "%d Hz asked for without a takeover, or on "
                                    "a phone with no choice: not kept",
               value);
    return;
  }
  tell(screen, (struct screen_message){
                   .type = SCREEN_SETTING, .setting = kind, .value = value});
}

/* On tilt.c's thread, which Java gets to know here. */
static bool sensors(void *data) {
  const struct screen *screen = data;
  JNIEnv *env;
  if ((*screen->vm)->AttachCurrentThreadAsDaemon(screen->vm, &env, NULL) != 0)
    return false;
  return (*env)->CallStaticBooleanMethod(env, screen->java, screen->sensors);
}

static void tilted(void *data, int turn) {
  tell(data, (struct screen_message){.type = SCREEN_TILT, .value = turn});
}

static void leave(void *data) {
  tell(data, (struct screen_message){.type = SCREEN_LEAVE});
}

static void menu(void *data, bool there) {
  tell(data, (struct screen_message){.type = SCREEN_MENU, .value = there});
}

static void move(void *data) {
  tell(data, (struct screen_message){.type = SCREEN_MOVE});
}

static long long now_ms(void) {
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return now.tv_sec * 1000LL + now.tv_nsec / 1000000;
}

/* zygone holds the GPU's clock up while these come. Android's own boosts never
 * see the guest. */
static void active(void *data, bool touch) {
  struct screen *screen = data;
  const long long now = now_ms();
  if (now - screen->active_at >= ACTIVE_MS) {
    screen->active_at = now;
    tell(screen, (struct screen_message){.type = SCREEN_ACTIVE});
  }
  if (touch && now - screen->touched_at >= ACTIVE_MS) {
    screen->touched_at = now;
    (*screen->env)
        ->CallStaticVoidMethod(screen->env, screen->java, screen->touched);
    if ((*screen->env)->ExceptionCheck(screen->env)) { /* Power catches all */
      (*screen->env)->ExceptionDescribe(screen->env);
      (*screen->env)->ExceptionClear(screen->env);
    }
  }
}

/* After a call of one of Screen's static methods. Without it nobody could see
 * the panel, so a failure ends the visit. */
static void called(struct screen *screen) {
  if ((*screen->env)->ExceptionCheck(screen->env)) {
    (*screen->env)->ExceptionDescribe(screen->env);
    (*screen->env)->ExceptionClear(screen->env);
    server_stop(screen->server);
  }
}

static void call(struct screen *screen, jmethodID method, jint value) {
  (*screen->env)
      ->CallStaticVoidMethod(screen->env, screen->java, method, value);
  called(screen);
}

static void power(struct screen *screen, jint backlight) {
  (*screen->env)
      ->CallStaticVoidMethod(screen->env, screen->java, screen->power,
                             backlight, screen->panel.hz);
  called(screen);
}

/* What a takeover holds the panel at: the rate that was picked, if this panel
 * has it, else the fastest that Android let apps draw at. */
static int held(struct screen *screen, int picked) {
  JNIEnv *env = screen->env;
  if (!screen->rate_count) {
    const jintArray rates =
        (*env)->CallStaticObjectMethod(env, screen->java, screen->rates);
    if ((*env)->ExceptionCheck(env)) { /* Power catches all */
      (*env)->ExceptionDescribe(env);
      (*env)->ExceptionClear(env);
      return screen->fastest;
    }
    const int count = (*env)->GetArrayLength(env, rates);
    screen->rate_count = count < RATES_MOST ? count : RATES_MOST;
    /* The fastest ones, should there ever be more. */
    (*env)->GetIntArrayRegion(env, rates, count - screen->rate_count,
                              screen->rate_count, screen->rate);
    (*env)->DeleteLocalRef(env, rates);
    server_rates(screen->server, screen->rate, screen->rate_count);
  }
  if (has_rate(screen, picked))
    return picked;
  if (picked)
    server_log("the panel has no %d Hz to hold: it gets %d", picked,
               screen->fastest);
  return screen->fastest;
}

/* The guest may be shown on another screen than before. */
static void show(struct screen *screen, const struct control_message *m) {
  struct panel *panel = &screen->panel;
  const bool another = m->width != panel->glass.width ||
                       m->height != panel->glass.height + panel->top ||
                       m->hz != panel->hz;
  if (another) {
    panel->glass.width = m->width;
    panel->glass.height = m->height;
    panel->glass.width_mm = m->width_mm;
    panel->glass.height_mm = m->height_mm;
    panel->hz = m->hz;
    panel->camera = m->top;
    panel->top = 0;
    panel_camera(panel, m->cutout != 0 || m->top <= 0);
    layer_view(panel, m->turn, m->zoom);
    server_resized(screen->server);
  }
  (*screen->env)
      ->CallStaticVoidMethod(screen->env, screen->java, screen->show,
                             m->backlight, (jlong)m->monitor, m->width,
                             m->height, m->hz);
  called(screen);
  if (another)
    layer_size(m->width, m->height);
  screen->on_monitor = m->monitor != 0;
  server_monitor(screen->server, m->monitor != 0, m->monitor != 0);
}

/* One message of zygone's, false when none waits. */
static bool obey(int control_fd, struct screen *screen) {
  struct control_message message;
  struct iovec iov = {&message, sizeof(message)};
  union {
    char bytes[CMSG_SPACE(sizeof(int))];
    struct cmsghdr align;
  } ancillary;
  struct msghdr header = {.msg_iov = &iov,
                          .msg_iovlen = 1,
                          .msg_control = &ancillary,
                          .msg_controllen = sizeof(ancillary)};
  const ssize_t size =
      recvmsg(control_fd, &header, MSG_CMSG_CLOEXEC | MSG_DONTWAIT);
  if (size < 0 && (errno == EAGAIN || errno == EINTR))
    return false;
  if (size != (ssize_t)sizeof(message)) {
    server_stop(screen->server); /* zygone is gone */
    return false;
  }
  int fd = -1;
  const struct cmsghdr *extra = CMSG_FIRSTHDR(&header);
  if (extra && extra->cmsg_level == SOL_SOCKET &&
      extra->cmsg_type == SCM_RIGHTS)
    memcpy(&fd, CMSG_DATA(extra), sizeof(fd));
  if (message.type == CONTROL_SHOW || message.type == CONTROL_WAKE)
    screen->lit = true;
  if (message.type == CONTROL_HIDE || message.type == CONTROL_SLEEP)
    screen->lit = false;
  if ((message.type == CONTROL_SHOW || message.type == CONTROL_WAKE) &&
      message.backlight >= 0) { /* Android's UI is gone */
    screen->fastest = message.hz;
    message.hz = held(screen, message.refresh);
  }
  switch (message.type) {
  case CONTROL_SHOW:
    if (fd >= 0 &&
        !server_add_touch(screen->server, fd, message.touch_max_x,
                          message.touch_max_y, message.touch_pressure))
      close(fd);
    show(screen, &message);
    brightness(screen, 0);
    server_show(screen->server);
    break;
  case CONTROL_DEVICE:
    if (fd >= 0 && message.pad.width > 0)
      server_add_pad(screen->server, fd, &message.pad);
    else if (fd >= 0 && message.pen.width > 0)
      server_add_pen(screen->server, fd, &message.pen);
    else if (fd >= 0)
      server_add_device(screen->server, fd, message.keyboard, message.mouse);
    break;
  case CONTROL_MONITOR: /* asked of a guest on the phone's own screen too */
    server_takeover(screen->server, message.takeover != 0);
    server_monitor(screen->server, message.monitor != 0, screen->on_monitor);
    break;
  case CONTROL_HINTED:
    server_hinted(screen->server, message.hinted != 0);
    break;
  case CONTROL_MOUSE:
    server_mouse_speed(screen->server, message.speed);
    break;
  case CONTROL_TOUCHPAD:
    server_touchpad(screen->server, message.touchpad != 0);
    break;
  case CONTROL_TURN:
    if (message.turn % 90 == 0 && message.turn >= 0 && message.turn < 360 &&
        message.turn != screen->panel.turn) {
      layer_view(&screen->panel, message.turn, screen->panel.zoom);
      server_resized(screen->server);
    }
    break;
  case CONTROL_AUTO:
    screen->follow = message.follow != 0;
    server_auto(screen->server, screen->follow);
    break;
  case CONTROL_TURNS:
    server_turns(screen->server, message.barred);
    break;
  case CONTROL_ZOOM:
    if (message.zoom >= ZOOM_LEAST && message.zoom <= ZOOM_MOST &&
        message.zoom != screen->panel.zoom) {
      layer_view(&screen->panel, screen->panel.turn, message.zoom);
      server_resized(screen->server);
    }
    break;
  case CONTROL_BUTTON:
    server_menu_place(screen->server, message.button);
    break;
  case CONTROL_CUTOUT:
    if (screen->panel.camera > 0 &&
        (message.cutout != 0) != (screen->panel.top == 0)) {
      panel_camera(&screen->panel, message.cutout != 0);
      layer_view(&screen->panel, screen->panel.turn, screen->panel.zoom);
      server_resized(screen->server);
    }
    break;
  case CONTROL_REFRESH:
    if (screen->rate_count) { /* without a takeover there is none to pick */
      const int hz = held(screen, message.refresh);
      if (hz == screen->panel.hz)
        break;
      screen->panel.hz = hz;
      server_resized(screen->server);
      if (screen->lit) /* else CONTROL_WAKE has it */
        call(screen, screen->refresh, hz);
    }
    break;
  case CONTROL_VOLUME:
    server_volume(screen->server, message.louder > 0);
    break;
  case CONTROL_PIN:
    call(screen, screen->pin, message.pin);
    break;
  case CONTROL_GPU:
    if (fd >= 0)
      server_add_gpu(screen->server, message.pid, fd);
    break;
  case CONTROL_CLIENT:
    if (fd >= 0)
      server_add_client(screen->server, fd);
    else
      server_log("a client came without its connection");
    break;
  case CONTROL_EMPTY:
    server_empty_ms(screen->server, message.empty_ms);
    break;
  case CONTROL_HIDE:
    server_hide(screen->server);
    call(screen, screen->hide, 0);
    break;
  case CONTROL_SLEEP:
    server_lock_key(screen->server); /* first: then it hears nothing */
    server_sleep(screen->server);
    power(screen, -1);
    break;
  case CONTROL_WAKE:
    if (message.hz != screen->panel.hz) { /* a takeover of a shown desktop */
      screen->panel.hz = message.hz;
      server_resized(screen->server);
    }
    power(screen, message.backlight);
    server_show(screen->server);
    break;
  case CONTROL_POWER: {
    const bool sleeps =
        (*screen->env)
            ->CallStaticBooleanMethod(screen->env, screen->java, screen->sleep);
    called(screen);
    if (sleeps)
      server_lock_key(screen->server);
    break;
  }
  }
  if (!tilt_follow(screen->follow && screen->lit && !screen->on_monitor,
                   (struct tilt_events){sensors, tilted, screen}))
    LOGE("no auto-rotate: no thread for it");
  return true;
}

/* All that waits. One each time round the loop, "hide" would come seconds late
 * behind the answers to a guest that turns the picture again and again. */
static void control(int control_fd, void *data) {
  for (int i = 0; i < 300 && obey(control_fd, data); i++) {
  }
}

/* Android tells a thread that has a looper when a refresh starts, and ours
 * has none: it waits for clients. So one thread only listens for that. */
static AChoreographer *choreographer;
static int vsync_write;

static void refreshed(int64_t time, void *data) {
  (void)time;
  (void)data;
  const char one = 1;
  /* A full pipe means the server has more of them waiting than it can use. */
  if (write(vsync_write, &one, 1) != 1 && errno != EAGAIN)
    LOGE("a refresh went unseen: %s", strerror(errno));
}

static void *listen_for_vsync(void *ready) {
  ALooper_prepare(0);
  choreographer = AChoreographer_getInstance();
  sem_post(ready);
  while (choreographer)
    ALooper_pollOnce(-1, NULL, NULL, NULL);
  return NULL;
}

#define PACED 21    /* refreshes, a quarter of a second at 90 Hz */
#define NONE_MS 100 /* no refresh for this long: the panel is off */

/* Not on the stack: a refresh that never came may still be told of later. */
static struct {
  int64_t last, took[PACED];
  int count;
} paced;

static void pace_refreshed(int64_t time, void *data) {
  (void)data;
  if (paced.last && paced.count < PACED)
    paced.took[paced.count++] = time - paced.last;
  paced.last = time;
}

static int shorter(const void *a, const void *b) {
  const int64_t x = *(const int64_t *)a, y = *(const int64_t *)b;
  return (x > y) - (x < y);
}

/* From the same clock as the guest's frames, whatever SurfaceFlinger says its
 * mode is. The middle one, as this thread may miss a refresh. */
JNIEXPORT jfloat JNICALL Java_zygone_Power_pace(JNIEnv *env, jclass java) {
  (void)env;
  (void)java;
  ALooper_prepare(0);
  AChoreographer *const clock = AChoreographer_getInstance();
  memset(&paced, 0, sizeof(paced));
  while (clock && paced.count < PACED) {
    const int64_t last = paced.last;
    AChoreographer_postFrameCallback64(clock, pace_refreshed, NULL);
    while (paced.last == last)
      if (ALooper_pollOnce(NONE_MS, NULL, NULL, NULL) == ALOOPER_POLL_TIMEOUT)
        return 0;
  }
  if (!clock)
    return 0;
  qsort(paced.took, PACED, sizeof(paced.took[0]), shorter);
  const int64_t middle = paced.took[PACED / 2];
  return middle > 0 ? 1e9f / (float)middle : 0;
}

/* Called from the server's thread: Android passes it on to the other one. */
static void vsync(struct panel *panel) {
  (void)panel;
  AChoreographer_postFrameCallback64(choreographer, refreshed, NULL);
}

static bool vsync_init(struct panel *panel) {
  int ends[2];
  sem_t ready;
  pthread_t thread;
  if (pipe2(ends, O_CLOEXEC | O_NONBLOCK) < 0 || sem_init(&ready, 0, 0) < 0)
    return false;
  panel->vsync_fd = ends[0];
  vsync_write = ends[1];
  if (pthread_create(&thread, NULL, listen_for_vsync, &ready) != 0)
    return false;
  pthread_detach(thread);
  sem_wait(&ready);
  sem_destroy(&ready);
  return choreographer != NULL;
}

JNIEXPORT void JNICALL Java_zygone_Screen_unplugged(JNIEnv *env, jclass java,
                                                    jint control_fd) {
  (void)env;
  (void)java;
  tell(&(const struct screen){.control_fd = control_fd},
       (struct screen_message){.type = SCREEN_UNPLUGGED});
}

JNIEXPORT jboolean JNICALL Java_zygone_Screen_serve(
    JNIEnv *env, jclass java, jobject surface, jint listen_fd, jint control_fd,
    jint width, jint height, jint hz, jint width_mm, jint height_mm,
    jint empty_ms, jint top, jint speaker_fd, jint turn, jint zoom,
    jint settings_fd, jint cutout) {
  struct stat gpu;
  struct screen screen = {
      .panel = {.glass = {width, height, width_mm, height_mm},
                .hz = hz,
                .camera = top,
                .gpu = stat("/dev/dri/renderD128", &gpu) == 0 ? gpu.st_rdev : 0,
                .lock = lock,
                .post = post,
                .vsync = vsync},
      .window = ANativeWindow_fromSurface(env, surface),
      .control_fd = control_fd,
      .env = env,
      .java = (*env)->NewGlobalRef(env, java),
      .show = (*env)->GetStaticMethodID(env, java, "show", "(IJIII)V"),
      .hide = (*env)->GetStaticMethodID(env, java, "hide", "()V"),
      .power = (*env)->GetStaticMethodID(env, java, "power", "(II)V"),
      .sleep = (*env)->GetStaticMethodID(env, java, "sleepOrWake", "()Z"),
      .pin = (*env)->GetStaticMethodID(env, java, "pin", "(I)V"),
      .touched = (*env)->GetStaticMethodID(env, java, "touched", "()V"),
      .brightness = (*env)->GetStaticMethodID(env, java, "brightness", "(I)I"),
      .sensors = (*env)->GetStaticMethodID(env, java, "sensors", "()Z"),
      .rates = (*env)->GetStaticMethodID(env, java, "rates", "()[I"),
      .refresh = (*env)->GetStaticMethodID(env, java, "refresh", "(I)V"),
  };
  panel_camera(&screen.panel, cutout != 0 || top <= 0);
  if ((*env)->GetJavaVM(env, &screen.vm) != 0 || !screen.window ||
      !screen.show || !screen.hide || !screen.power || !screen.sleep ||
      !screen.pin || !screen.touched || !screen.brightness || !screen.sensors ||
      !screen.rates || !screen.refresh ||
      ANativeWindow_setBuffersGeometry(screen.window, width, height,
                                       WINDOW_FORMAT_RGBA_8888) != 0)
    return JNI_FALSE;
  if (!vsync_init(&screen.panel)) {
    LOGE("Android does not say when the panel refreshes");
    return JNI_FALSE;
  }
  panel_view(&screen.panel, turn == 90 || turn == 180 || turn == 270 ? turn : 0,
             zoom >= ZOOM_LEAST && zoom <= ZOOM_MOST ? zoom : 100);
  layer_init(&screen.panel, screen.window);
  screen.server = server_create(listen_fd, &screen.panel,
                                &(struct server_events){.picture = picture,
                                                        .gpu_user = gpu_user,
                                                        .active = active,
                                                        .setting = setting,
                                                        .leave = leave,
                                                        .menu = menu,
                                                        .move = move,
                                                        .data = &screen,
                                                        .empty_ms = empty_ms});
  if (!screen.server)
    return JNI_FALSE;
  server_watch(screen.server, control_fd, control, &screen);
  server_settings(screen.server, settings_fd);
  if (!speaker_start(speaker_fd))
    LOGE("no sound: no thread for it");
  server_run(screen.server);
  tilt_follow(false, (struct tilt_events){0});
  call(&screen, screen.pin, 0); /* Android's media volume as it was */
  server_destroy(screen.server);
  ANativeWindow_release(screen.window);
  return JNI_TRUE;
}
