/* Copyright (C) 2026 ravindu644 <droidcasts@protonmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later */
/* The daemon: keeps the socket and pipes in its own folder, lets each client
 * in, gives the panel to a guest, and takes it back. */
#include "zygone.h"

#include "../clawd/clawd.h"
#include "control.h"
#include "guest_files.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/signalfd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define LOCK ZG_DIR "/lock"
#define LOG ZG_DIR "/log"
#define MOUSE ZG_DIR "/mouse"       /* its speed in percent */
#define TOUCHPAD ZG_DIR "/touchpad" /* 1 if the touchscreen moves it */
/* Degrees the picture is turned, and percent it is shown larger: a monitor has
 * its own, as what suits a phone in the hand does not suit it. */
#define TURN (on_monitor() ? ZG_DIR "/turn-monitor" : ZG_DIR "/turn")
#define ZOOM (on_monitor() ? ZG_DIR "/zoom-monitor" : ZG_DIR "/zoom")
#define AUTO ZG_DIR "/auto"       /* 1: it turns with the phone */
#define TURNS ZG_DIR "/turns"     /* those the arrows leave out, as bits */
#define MONITOR ZG_DIR "/monitor" /* the one the guest was moved to last */
#define BUTTON ZG_DIR "/button"   /* where the menu's button was put */
#define HINTED ZG_DIR "/hinted"   /* 1: the menu need not say how to go back */
#define CUTOUT ZG_DIR "/cutout"   /* 1: the picture goes under the camera */
#define REFRESH ZG_DIR "/refresh" /* the rate picked for takeovers, in Hz */
#define REQUEST ZG_DIR "/request" /* what `zygone takeover` asks the daemon */
#define ANSWER ZG_DIR "/answer"   /* and what the daemon answered */
#define SHOWN "shown"             /* its yes to `zygone show` */

/* A refused guest that connects again and again adds a line each time, some
 * megabytes a second, until /data is full. */
#define LOG_MOST (1024 * 1024)
/* Appended to: after trim_log() a write goes to the new end, not the old. */
#define LOG_FLAGS (O_WRONLY | O_CREAT | O_TRUNC | O_APPEND | O_CLOEXEC)

/* After Volume Down, a desktop that restarts itself must not take the panel
 * right back. */
#define REST_SECONDS 5

/* How long the panel stays with the guest after its last window. A container
 * that booted for us is stopped after that, so its desktop gets time to
 * restart. */
#define EMPTY_MS 2000
#define EMPTY_BOOTED_MS 10000

/* How long Volume Down is held to leave a takeover. A short press there is for
 * the volume. */
#define HOLD_MS 5000
/* The GPU's floor goes when the screen has said nothing for this long: two of
 * its messages missed. */
#define FLOOR_MS (ACTIVE_MS * 5 / 2)

/* With this much unread by the screen process, new clients wait outside: a
 * guest that connects by the hundred must leave room for what else it is told.
 */
#define CROWD_BYTES 65536

/* How long a container has from its start to its first window. */
#define BOOT_SECONDS 90

/* How long a guest that restarts may be gone during a takeover: what a
 * container gets to start. */
#define RESTART_SECONDS 40
/* What `zygone stop` waits for: a container that has to stop first takes up to
 * a minute, and then auto-rotate up to RESTORE_SECONDS below. */
#define STOP_SECONDS 200
/* How long Android's auto-rotate waits to be given back for 'settings' to
 * answer: after a takeover Android's UI is back in 25 to 50 s, at boot later.
 */
#define RESTORE_SECONDS 120
#define RESTORE_AT_BOOT_SECONDS 600

static sigset_t blocked;
static bool logging; /* standard output is LOG */

/* The screen process writes there too, so the file is looked at, not what we
 * write. */
void trim_log(void) {
  struct stat st;
  if (logging && fstat(STDOUT_FILENO, &st) == 0 && st.st_size > LOG_MOST &&
      ftruncate(STDOUT_FILENO, 0) == 0)
    printf("the log was full, and begins again here\n");
}

static bool kept(const char *path, int32_t *number) {
  FILE *file = fopen(path, "re");
  const bool found = file && fscanf(file, "%d", number) == 1;
  if (file)
    fclose(file);
  return found;
}

static bool keep_number(const char *path, int number) {
  char text[16];
  const int size = snprintf(text, sizeof(text), "%d\n", number);
  mkdir(ZG_DIR, 0755);
  return write_file(path, text, (size_t)size, 0600);
}

/* What the guest wrote into its control pipe, kept as the command would keep
 * it. The screen process read that from the guest, so the range is checked
 * again here, as root. */
static bool keep_setting(int kind, int value) {
  const char *const path =
      kind == CONTROL_MOUSE && value >= MOUSE_LEAST && value <= MOUSE_MOST
          ? MOUSE
      : kind == CONTROL_TOUCHPAD && (value == 0 || value == 1) ? TOUCHPAD
      : kind == CONTROL_TURN && value >= 0 && value < 360 && value % 90 == 0
          ? TURN
      : kind == CONTROL_AUTO && (value == 0 || value == 1)       ? AUTO
      : kind == CONTROL_TURNS && value >= 0 && value < TURNS_ALL ? TURNS
      : kind == CONTROL_ZOOM && value >= ZOOM_LEAST && value <= ZOOM_MOST ? ZOOM
      : kind == CONTROL_BUTTON && value >= 0 && value < 2000 ? BUTTON
      : kind == CONTROL_CUTOUT && (value == 0 || value == 1) ? CUTOUT
      : kind == CONTROL_REFRESH && value >= REFRESH_LEAST &&
              value <= REFRESH_MOST
          ? REFRESH
      : kind == CONTROL_HINTED && (value == 0 || value == 1) ? HINTED
                                                             : NULL;
  return path && keep_number(path, value);
}

static pid_t start_screen(const struct screen_info *screen,
                          const struct guest_fds *guest, int control_fd,
                          int empty_ms) {
  const pid_t pid = fork();
  if (pid != 0)
    return pid;
  char numbers[15][12];
  int32_t turn = 0, zoom = 100, cutout = 0;
  kept(TURN, &turn);
  kept(ZOOM, &zoom);
  kept(CUTOUT, &cutout);
  /* Out of the way first: one of these may be 4 to 6 itself. */
  const int control_copy = fcntl(control_fd, F_DUPFD, 10),
            speaker_copy = fcntl(guest->speaker, F_DUPFD, 10),
            settings_copy = fcntl(guest->control, F_DUPFD, 10);
  dup2(control_copy, 4);
  dup2(speaker_copy, 5);
  dup2(settings_copy, 6);
  /* No listen socket: the root side lets each client in, and hands it over. */
  const int values[] = {-1,
                        4,
                        screen->width,
                        screen->height,
                        screen->hz,
                        screen->width_mm,
                        screen->height_mm,
                        empty_ms,
                        screen->top,
                        5,
                        turn,
                        zoom,
                        6,
                        cutout,
                        screen->turn > 0 ? screen->turn : 0};
  for (int i = 0; i < 15; i++)
    snprintf(numbers[i], sizeof(numbers[i]), "%d", values[i]);
  /* It reads messages from a guest we may not trust, so it is not root. */
  exec_java(7, (const char *const[]){
                   "zygone.Screen", PAYLOAD_LIB, numbers[0], numbers[1],
                   numbers[2], numbers[3], numbers[4], numbers[5], numbers[6],
                   numbers[7], numbers[8], numbers[9], numbers[10], numbers[11],
                   numbers[12], numbers[13], numbers[14], NULL});
  return -1;
}

static long long now_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return ts.tv_sec * 1000LL + ts.tv_nsec / 1000000;
}

/* What the screen process has not read yet, in bytes as the kernel counts them:
 * it takes some 200 KB, 270 messages, and then a send waits. */
static int unread(int screen_fd) {
  int bytes = 0;
  return ioctl(screen_fd, TIOCOUTQ, &bytes) == 0 ? bytes : 0;
}

static void volume(int screen_fd, int louder) {
  const struct control_message message = {.type = CONTROL_VOLUME,
                                          .louder = louder};
  send_fd(screen_fd, &message, sizeof(message), -1);
}

static void power(int screen_fd, bool on, int backlight, int hz) {
  struct control_message message = {.type = on ? CONTROL_WAKE : CONTROL_SLEEP,
                                    .backlight = backlight,
                                    .hz = hz};
  kept(REFRESH, &message.refresh);
  send_fd(screen_fd, &message, sizeof(message), -1);
}

/* Without a takeover: Android puts the phone to sleep and wakes it, and the
 * screen process asks it to. */
static void power_key(int screen_fd) {
  const struct control_message message = {.type = CONTROL_POWER};
  /* The key woke the kernel for a moment only, and it must not sleep again
   * before Android was asked. Two seconds, in ns. */
  static const char awake[] = "zygone.power 2000000000";
  const int fd = open("/sys/power/wake_lock", O_WRONLY | O_CLOEXEC);
  if (fd < 0 || write(fd, awake, sizeof(awake) - 1) < 0)
    perror("/sys/power/wake_lock");
  if (fd >= 0)
    close(fd);
  send_fd(screen_fd, &message, sizeof(message), -1);
}

/* What `zygone mouse`, `touchpad`, `rotate`, `auto-rotate`, `orientations`,
 * `scale` and `refresh` kept. */
static void send_mouse(int screen_fd) {
  struct control_message speed = {.type = CONTROL_MOUSE},
                         pad = {.type = CONTROL_TOUCHPAD},
                         turn = {.type = CONTROL_TURN},
                         turns = {.type = CONTROL_TURNS},
                         follow = {.type = CONTROL_AUTO},
                         zoom = {.type = CONTROL_ZOOM},
                         button = {.type = CONTROL_BUTTON},
                         cutout = {.type = CONTROL_CUTOUT},
                         refresh = {.type = CONTROL_REFRESH},
                         hinted = {.type = CONTROL_HINTED};
  if (kept(MOUSE, &speed.speed))
    send_fd(screen_fd, &speed, sizeof(speed), -1);
  if (kept(TOUCHPAD, &pad.touchpad))
    send_fd(screen_fd, &pad, sizeof(pad), -1);
  if (kept(TURN, &turn.turn))
    send_fd(screen_fd, &turn, sizeof(turn), -1);
  if (kept(AUTO, &follow.follow))
    send_fd(screen_fd, &follow, sizeof(follow), -1);
  if (kept(TURNS, &turns.barred))
    send_fd(screen_fd, &turns, sizeof(turns), -1);
  if (kept(ZOOM, &zoom.zoom))
    send_fd(screen_fd, &zoom, sizeof(zoom), -1);
  if (kept(BUTTON, &button.button))
    send_fd(screen_fd, &button, sizeof(button), -1);
  if (kept(CUTOUT, &cutout.cutout))
    send_fd(screen_fd, &cutout, sizeof(cutout), -1);
  if (kept(REFRESH, &refresh.refresh))
    send_fd(screen_fd, &refresh, sizeof(refresh), -1);
  if (kept(HINTED, &hinted.hinted))
    send_fd(screen_fd, &hinted, sizeof(hinted), -1);
}

/* Only the one that was asked for. A tap of four fingers makes the touchscreen
 * a touchpad for this visit alone, and the kept ones would undo it. */
static void send_setting(int screen_fd, int kind, int value) {
  const struct control_message message = {.type = kind,
                                          .speed = value,
                                          .touchpad = value,
                                          .turn = value,
                                          .barred = value,
                                          .follow = value,
                                          .zoom = value,
                                          .button = value,
                                          .cutout = value,
                                          .refresh = value,
                                          .hinted = value};
  send_fd(screen_fd, &message, sizeof(message), -1);
}

static bool auto_rotates(void) {
  int32_t on = 0;
  return kept(AUTO, &on) && on == 1;
}

/* The phone was turned: the picture goes along, to one that is not left out. */
static void tilted(int screen_fd, int turn) {
  int32_t now = 0, barred = 0;
  kept(TURN, &now);
  kept(TURNS, &barred);
  if (!on_monitor() && auto_rotates() && turn != now && turn >= 0 &&
      turn < 360 && !(barred >> turn / 90 & 1) &&
      keep_setting(CONTROL_TURN, turn))
    send_setting(screen_fd, CONTROL_TURN, turn);
}

static void send_devices(int screen_fd, struct input *input) {
  int fd;
  bool keyboard, mouse;
  struct touchpad pad;
  struct pen pen;
  while (input_new_device(input, &fd, &keyboard, &mouse, &pad, &pen)) {
    const struct control_message message = {.type = CONTROL_DEVICE,
                                            .keyboard = keyboard,
                                            .mouse = mouse,
                                            .pad = pad,
                                            .pen = pen};
    send_fd(screen_fd, &message, sizeof(message), fd);
    printf("%s%s%s%s%s\n", keyboard ? "keyboard" : "",
           keyboard && mouse ? " and " : "", mouse ? "mouse" : "",
           pad.width ? "touchpad" : "", pen.width ? "pen" : "");
  }
}

/* Without a takeover: Android's UI shows again and has the touchscreen and the
 * keys, while the guest stays connected, and still, as nothing is shown. */
static void pin(int screen_fd, bool on) {
  const struct control_message message = {.type = CONTROL_PIN, .pin = on};
  send_fd(screen_fd, &message, sizeof(message), -1);
}

/* The volume keys and Power are the guest's while it is shown, and Android's
 * media volume on the speaker waits at its top, so the guest's volume is the
 * one. In a takeover nobody else reads the keys; without one they are taken
 * from Android, and a phone that cannot pass its other keys on keeps them
 * Android's, with two volumes. */
static bool guest_keys(int screen_fd, struct input *input, bool takeover) {
  const bool keys = takeover || input_take_keys(input);
  if (keys)
    pin(screen_fd, true);
  else
    printf(
        "the phone's keys stay Android's: another program holds them, or there "
        "is no /dev/uinput to pass its other keys on\n");
  return keys;
}

static void hide(int screen_fd, struct input *input, long long *floor_until) {
  const struct control_message message = {.type = CONTROL_HIDE};
  send_fd(screen_fd, &message, sizeof(message), -1);
  pin(screen_fd, false);
  input_close(input);
  floor_release("");
  rotation_release();
  monitor_release();
  *floor_until = 0;
  printf("Android shows; `zygone show` brings the guest back\n");
}

static struct control_message show_on(const struct screen_info *screen,
                                      int backlight) {
  struct control_message show = {.type = CONTROL_SHOW,
                                 .backlight = backlight,
                                 .monitor = screen->monitor,
                                 .width = screen->width,
                                 .height = screen->height,
                                 .hz = screen->hz,
                                 .width_mm = screen->width_mm,
                                 .height_mm = screen->height_mm,
                                 .top = screen->top,
                                 .zoom = 100};
  kept(TURN, &show.turn);
  kept(ZOOM, &show.zoom);
  kept(CUTOUT, &show.cutout);
  kept(REFRESH, &show.refresh);
  return show;
}

/* Beside a monitor the phone is Android's: its touchscreen, its rotation and
 * its keys. Only what is plugged in is the guest's. The keys are listened to,
 * as Volume Down held is the way back there too. */
static void input_beside(struct input *input) {
  input_open(input, false);
  input_watch(input);
}

/* As when the guest was shown first, with Android's UI still up. */
static bool show_again(int screen_fd, struct input *input,
                       const struct screen_info *screen) {
  if (screen->monitor)
    monitor_take(screen->monitor);
  struct control_message message = show_on(screen, -1);
  if (screen->monitor) {
    input_beside(input);
  } else if (input_open(input, true)) {
    message.touch_max_x = input->max_x;
    message.touch_max_y = input->max_y;
    message.touch_pressure = input->pressure;
  }
  send_fd(screen_fd, &message, sizeof(message),
          screen->monitor ? -1 : input->touch);
  send_mouse(screen_fd);
  if (input->watch >= 0)
    send_devices(screen_fd, input);
  if (screen->monitor)
    return false;
  rotation_hold(android_turn()); /* Android may have turned meanwhile */
  return guest_keys(screen_fd, input, false);
}

/* What has to be known before Android's UI is gone. */
struct booted {
  struct screen_info screen;
  int backlight;
};

enum end { END_GUEST, END_VOLUME_DOWN, END_STOPPED, END_FAILED, END_TAKEOVER };

/* The daemon, between visits and during them. */
struct daemon {
  struct guest_fds guest; /* the socket and the pipes, in HOST_DIR */
  int signal_fd;
  struct owner owner; /* the guest whose desktop is shown */
  pid_t virgl;        /* the VirGL process, 0 before it is started */
  int virgl_alive;    /* can be read when that is gone */
  pid_t splash;       /* Clawd while a container boots, a client of our own */
  bool taken;         /* a takeover runs: Android's UI is stopped */
  struct booted booted;
  char container[128]; /* the takeover's container, "" for none */
  pid_t init;          /* its init, to tell a restart from a log out */
  bool restarts;       /* that init ended: the guest comes back */
  long long restarts_since;
  char request[128]; /* the container a visit ended for, to take over */
  pid_t let[64];     /* the clients let in this visit, for the GPU */
  unsigned long long let_start[64]; /* when each began: a pid comes again */
  int let_count;
};

static void close_files(const struct guest_fds *fds) {
  if (fds->listen >= 0)
    close(fds->listen);
  if (fds->virgl >= 0)
    close(fds->virgl);
  if (fds->speaker >= 0)
    close(fds->speaker);
  if (fds->control >= 0)
    close(fds->control);
}

/* A container's root may write here too, and a folder of its by one of our
 * names would keep us from starting at every boot. It goes aside: what is in it
 * is not ours to delete. */
static void clear(const char *path) {
  char aside[96];
  if (unlink(path) == 0 || errno == ENOENT)
    return;
  snprintf(aside, sizeof(aside), "%s-in-the-way-%lld", path,
           (long long)time(NULL));
  printf("%s was in the way: %s\n", path,
         rename(path, aside) == 0 ? "moved aside" : strerror(errno));
}

/* The folder stays: a container's bind mount needs it to be there. */
static void remove_files(void) {
  clear(HOST_SOCKET);
  clear(HOST_FRESH);
  clear(HOST_VIRGL);
  clear(HOST_SPEAKER);
  clear(HOST_CONTROL);
  clear(HOST_DIR "/env"); /* up to 1.5.0, and the folder outlives an update */
}

static bool files_failed(struct guest_fds *fds, const char *what) {
  perror(what);
  close_files(fds);
  remove_files();
  return false;
}

/* Any user of the guest may connect, like the one person in front of the
 * screen. */
static int listening(const char *path) {
  struct sockaddr_un address = {.sun_family = AF_UNIX};
  snprintf(address.sun_path, sizeof(address.sun_path), "%s", path);
  const int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if (fd < 0 ||
      (bind(fd, (const struct sockaddr *)&address, sizeof(address)) == 0 &&
       listen(fd, 16) == 0))
    return fd;
  close(fd);
  return -1;
}

/* The sockets and the pipes, in Zygone's own folder, which a container gets
 * with a bind mount. The screen's gets its name last, so a desktop that starts
 * the moment it appears finds it listening, and the rest there. */
static bool fill_folder(struct guest_fds *fds) {
  *fds = (struct guest_fds){-1, -1, -1, -1};
  mkdir(ZG_DIR, 0755);
  if (mkdir(HOST_DIR, 0755) < 0 && errno != EEXIST)
    return files_failed(fds, HOST_DIR);
  chmod(HOST_DIR, 0755);
  /* A socket left by a zygone that crashed would pass for this one. */
  remove_files();
  fds->listen = listening(HOST_FRESH);
  if (fds->listen < 0)
    return files_failed(fds, HOST_SOCKET);
  fds->virgl = listening(HOST_VIRGL);
  if (fds->virgl < 0)
    return files_failed(fds, HOST_VIRGL);
  /* Open for writing too, or it would end whenever the guest closes it. */
  fds->speaker =
      mkfifo(HOST_SPEAKER, 0666) == 0
          ? open(HOST_SPEAKER, O_RDWR | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW)
          : -1;
  if (fds->speaker < 0)
    return files_failed(fds, HOST_SPEAKER);
  /* Now, while it is empty. A pipe cannot be made smaller than what is in it,
   * and a guest may fill it before anybody plays it. */
  fcntl(fds->speaker, F_SETPIPE_SZ, SPEAKER_PIPE_BYTES);
  /* Anybody may write a setting, as anybody may use the screen. Nobody else
   * reads it: what one wrote is not another's to take. */
  fds->control =
      mkfifo(HOST_CONTROL, 0622) == 0
          ? open(HOST_CONTROL, O_RDWR | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW)
          : -1;
  if (fds->control < 0)
    return files_failed(fds, HOST_CONTROL);
  if (rename(HOST_FRESH, HOST_SOCKET) < 0)
    return files_failed(fds, HOST_SOCKET);
  return true;
}

/* The modes are the umask's, 0666 for the socket, and no file is changed by its
 * path: a container's root may have put a link to one of the phone's own files
 * in its place by then. */
static bool make_files(struct guest_fds *fds) {
  const mode_t before = umask(0111);
  const bool made = fill_folder(fds);
  umask(before);
  return made;
}

/* Starts the VirGL process again if it is gone. The socket stays open here, so
 * a program that connects meanwhile waits for the new one. */
static void keep_virgl(struct daemon *d) {
  if (!d->virgl ||
      (d->virgl > 0 && waitpid(d->virgl, NULL, WNOHANG) != d->virgl))
    return;
  if (d->virgl > 0) {
    printf("virgl: process %d is gone, another one starts\n", (int)d->virgl);
    close(d->virgl_alive);
    d->virgl_alive = -1;
  }
  d->virgl = virgl_start(d->guest.virgl, true, &d->virgl_alive);
}

/* When that process began, in clock ticks after boot, 0 if it is gone: a
 * pid can be another process's later, the pair cannot. */
static unsigned long long started(pid_t pid) {
  char path[32], text[512];
  snprintf(path, sizeof(path), "/proc/%d/stat", (int)pid);
  FILE *file = fopen(path, "re");
  const size_t n = file ? fread(text, 1, sizeof(text) - 1, file) : 0;
  if (file)
    fclose(file);
  text[n] = '\0';
  const char *field = strrchr(text, ')'); /* the name may hold spaces */
  unsigned long long start = 0;
  for (int i = 2; field && i < 22; i++)
    field = strchr(field + 1, ' ');
  if (field)
    sscanf(field + 1, "%llu", &start);
  return start;
}

/* Every client is let in here, as root, which may read whose it is: the screen
 * process, the system user, may not. The first one's PID namespace owns the
 * screen until the visit ends, and a client of another guest is closed. -1 if
 * nobody was let in. */
static int let_in(struct daemon *d) {
  const int fd = accept4(d->guest.listen, NULL, NULL, SOCK_CLOEXEC);
  if (fd < 0)
    return -1;
  struct ucred peer = {0};
  socklen_t size = sizeof(peer);
  if (getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &peer, &size) < 0)
    peer.pid = 0;
  const bool ours = d->splash > 0 && peer.pid == d->splash;
  const unsigned long long had = d->owner.ns;
  /* Before its namespace: of one that goes right after that, a start read later
   * would be 0, which every process that is gone has, and it would count as
   * alive for good. */
  const unsigned long long start = started(peer.pid);
  if (start && owner_admit(&d->owner, peer.pid, ours)) {
    const int room = (int)(sizeof(d->let) / sizeof(d->let[0]));
    if (d->let_count == room) { /* those gone make room */
      int kept = 0;
      for (int i = 0; i < d->let_count; i++)
        if (started(d->let[i]) == d->let_start[i]) {
          d->let_start[kept] = d->let_start[i];
          d->let[kept++] = d->let[i];
        }
      d->let_count = kept;
    }
    if (d->let_count < room) {
      d->let_start[d->let_count] = start;
      d->let[d->let_count++] = peer.pid;
    } else
      printf("%d clients this visit: pid %d gets no GPU file\n", room,
             (int)peer.pid);
    if (!had && d->owner.ns == ONE_NS)
      printf("the screen is pid %d's: this kernel has no PID namespaces, so "
             "every client counts as the same guest\n",
             (int)peer.pid);
    else if (!had && d->owner.ns)
      printf("the screen is the guest's of PID namespace %llu, pid %d's\n",
             d->owner.ns, (int)peer.pid);
    return fd;
  }
  const unsigned long long ns = ns_of(peer.pid);
  if (!ns)
    printf("refused pid %d: its PID namespace cannot be read: %s\n",
           (int)peer.pid, strerror(errno));
  else
    printf("refused pid %d: its PID namespace %llu is not the one shown, "
           "%llu\n",
           (int)peer.pid, ns, d->owner.ns);
  close(fd);
  return -1;
}

static void hand_over(int screen_fd, int client) {
  const struct control_message message = {.type = CONTROL_CLIENT};
  send_fd(screen_fd, &message, sizeof(message), client);
  close(client);
}

/* The screen process names the pid, and it reads what a guest sends. So only
 * for a client let in this visit: with this file its GPU memory can be read.
 * The namespace alone is not enough, as a chroot's is every app's. */
static void send_gpu(const struct daemon *d, int screen_fd, int pid) {
  const struct control_message message = {.type = CONTROL_GPU, .pid = pid};
  bool let = false;
  for (int i = 0; i < d->let_count; i++)
    let |= d->let[i] == pid && d->let_start[i] == started(pid);
  if (pid <= 0 || !let || ns_of(pid) != d->owner.ns)
    return;
  const int fd = borrow_device(pid, "/dev/kgsl-3d0");
  if (fd < 0)
    return; /* another GPU, and nothing to do */
  send_fd(screen_fd, &message, sizeof(message), fd);
  close(fd);
}

/* For the command that asked, which waits for it, and for the log. */
__attribute__((format(printf, 1, 2))) static void answer(const char *format,
                                                         ...) {
  char text[200];
  va_list args;
  va_start(args, format);
  const int size = vsnprintf(text, sizeof(text) - 1, format, args);
  va_end(args);
  if (size < 0)
    return;
  const size_t length = strlen(text);
  text[length] = '\n';
  write_file(ANSWER, text, length + 1, 0644);
  printf("%.*s", (int)length + 1, text);
}

/* What a command that sent SIGUSR2 asked. NOTHING was answered already. */
enum request { SHOW, SHOW_ON_PHONE, SHOW_ON_MONITOR, TAKEOVER, NOTHING };

/* With the container's name that `zygone takeover` gave, or "". */
static enum request take_request(char *name, size_t size) {
  char line[160] = "";
  FILE *file = fopen(REQUEST, "re");
  if (!file)
    return SHOW;
  const bool read_one = fgets(line, sizeof(line), file) != NULL;
  fclose(file);
  unlink(REQUEST);
  if (read_one && !strcmp(line, "phone\n"))
    return SHOW_ON_PHONE;
  if (read_one && !strcmp(line, "monitor\n"))
    return SHOW_ON_MONITOR;
  if (!read_one || strncmp(line, "takeover", 8) != 0)
    return SHOW;
  line[strcspn(line, "\n")] = '\0';
  if ((size_t)snprintf(name, size, "%s", line[8] == ' ' ? line + 9 : "") >=
      size) {
    /* Cut short, it would name another container, or none. */
    answer("refused: a container's name is at most %zu bytes", size - 1);
    return NOTHING;
  }
  return TAKEOVER;
}

/* The guest where it was asked for, without a takeover. `zygone show` alone, as
 * the app has it: hidden, it goes back to the monitor it was moved to last if
 * that one is plugged in, and to the phone otherwise. Shown on a monitor, it
 * comes to the phone. Returns what to answer. */
static const char *place(int screen_fd, struct input *input,
                         long long *floor_until, struct screen_info *screen,
                         bool *hidden, bool *keys, enum request asked) {
  const long long last = kept_monitor(MONITOR),
                  want = asked == SHOW_ON_MONITOR           ? ANY_MONITOR
                         : asked == SHOW && *hidden && last ? last
                                                            : 0;
  const bool from_monitor = !*hidden && screen->monitor;
  struct screen_info to = *screen, there;
  if ((want || screen->monitor) && !screen_read(&to, want))
    return "the screen's size could not be read";
  if (asked == SHOW_ON_MONITOR && !to.monitor)
    return "no monitor is plugged in";
  if (to.monitor)
    keep_monitor(MONITOR, to.monitor);
  else if (last &&
           (asked == SHOW_ON_PHONE || (asked == SHOW && from_monitor)) &&
           screen_read(&there, last) && there.monitor)
    keep_monitor(MONITOR, 0); /* by hand, and not as it is unplugged */
  if (*hidden || to.monitor != screen->monitor) {
    if (!*hidden)
      hide(screen_fd, input, floor_until);
    printf("showing the guest again\n");
    *screen = to;
    *keys = show_again(screen_fd, input, screen);
    *hidden = false;
  }
  return SHOWN;
}

/* ColorOS's refresh rate switch, which the screen process holds while the
 * panel is ours (Power.java), is the whole phone's. Given back here too: that
 * process may have been killed or crashed holding it. */
static void give_back_refresh_rate(void) {
  static bool oplus; /* only a yes is kept: without Android's UI it is gone */
  char out[128];
  if (!oplus)
    oplus =
        RUN(out, sizeof(out), "service", "check", "oplus_vrr_service") == 0 &&
        strstr(out, ": found");
  if (oplus)
    RUN(NULL, 0, "service", "call", "oplus_vrr_service", "1", "i32", "0");
}

/* One visit of a guest, from its first client until the panel is Android's
 * again. While a takeover runs, the panel already is the guest's. */
static enum end visit(struct daemon *d, int first) {
  const struct booted *const booted = d->taken ? &d->booted : NULL;
  const int signal_fd = d->signal_fd;
  struct screen_info screen;
  int pair[2];
  /* Android's UI may not have been there when the daemon started, at boot. */
  if (!booted &&
      (!check_ready(true) || !screen_read(&screen, kept_monitor(MONITOR)))) {
    close(first);
    return END_FAILED;
  }
  if (!booted)
    rotation_release(); /* what a killed daemon left held */
  if (booted)
    screen = booted->screen;
  if (screen.monitor)
    monitor_take(screen.monitor);
  if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, pair) < 0) {
    close(first);
    return END_FAILED;
  }
  /* A screen process that hangs reads nothing. We wait a second for room, not
   * for good, or nobody would hear Volume Down: see send_fd(). */
  const struct timeval second = {.tv_sec = 1};
  setsockopt(pair[0], SOL_SOCKET, SO_SNDTIMEO, &second, sizeof(second));
  const pid_t pid = start_screen(&screen, &d->guest, pair[1],
                                 booted ? EMPTY_BOOTED_MS : EMPTY_MS);
  close(pair[1]);
  if (pid < 0) {
    close(pair[0]);
    close(first);
    return END_FAILED;
  }
  hand_over(pair[0], first);
  struct input input = {.touch = -1, .watch = -1};
  bool asleep = false;
  long long held_since = 0;  /* Volume Down, 0 when it is up */
  long long floor_until = 0; /* the GPU's floor, 0 when it is not held */
  int backlight = -1;
  bool ours = booted != NULL;
  bool hidden = false; /* Android's UI shows, the guest stays: no takeover */
  bool shown = false;  /* a window was shown: the screen ends after the last */
  bool keys = false;   /* the volume keys and Power are the guest's */
  enum end end = END_GUEST;

  for (bool done = false; !done;) {
    trim_log();
    keep_virgl(d);
    const bool crowd = unread(pair[0]) > CROWD_BYTES;
    struct pollfd fds[4 + MAX_KEYS] = {
        {.fd = pair[0], .events = POLLIN},
        {.fd = signal_fd, .events = POLLIN},
        {.fd = input.watch, .events = POLLIN},
        {.fd = crowd ? -1 : d->guest.listen, .events = POLLIN}};
    for (int i = 0; i < input.key_count; i++)
      fds[4 + i] = (struct pollfd){.fd = input.keys[i], .events = POLLIN};
    const long long now = now_ms();
    long long wait = crowd ? 100 : 2000;
    if (held_since && held_since + HOLD_MS - now < wait)
      wait = held_since + HOLD_MS - now;
    if (floor_until && floor_until - now < wait)
      wait = floor_until - now;
    if (poll(fds, (nfds_t)(4 + input.key_count), wait > 0 ? (int)wait : 0) <
            0 &&
        errno != EINTR)
      break;
    if (floor_until && now_ms() >= floor_until) {
      floor_release("");
      floor_until = 0;
    }
    if (ours)
      takeover_tick(auto_rotates());
    /* A container that reboots itself: Clawd shows meanwhile. Its new
     * init is read here too, as the splash starts a visit at once. */
    if (booted && d->init > 0 && kill(d->init, 0) < 0) {
      printf("'%s' restarts\n", d->container);
      d->init = -1;
      d->restarts = true;
      d->restarts_since = now_ms();
      done = true;
    } else if (booted && *d->container && d->init < 0 &&
               (d->init = container_pid(d->container)) > 0) {
      d->restarts = false;
    } else if (booted && d->restarts &&
               now_ms() - d->restarts_since >= RESTART_SECONDS * 1000LL) {
      /* The splash's own visit: serve() never looks while it runs. */
      printf("'%s' did not come back in %d seconds\n", d->container,
             RESTART_SECONDS);
      done = true;
    }
    /* Before a window, the screen has no clock to end on: a visit whose
     * clients are all gone ends here, and frees the screen for another. */
    if (!shown && !done) {
      bool alive = false;
      for (int i = 0; i < d->let_count; i++)
        alive |= started(d->let[i]) == d->let_start[i];
      if (!alive) {
        printf("its clients left before a window showed\n");
        done = true;
      }
    }
    /* Another client: let in, or not. Not into a visit that ends, whose screen
     * process would take it along: it waits in the queue for the next one. */
    if (fds[3].revents && !done) {
      const int client = let_in(d);
      if (client >= 0)
        hand_over(pair[0], client);
    }
    for (int i = 0; i < input.key_count; i++) {
      if (!fds[4 + i].revents)
        continue;
      const struct pressed pressed = input_pressed(&input, i);
      if (pressed.volume_down)
        held_since = now_ms();
      if (pressed.volume_down_released) {
        if (held_since && keys && now_ms() - held_since < HOLD_MS)
          volume(pair[0], -1);
        held_since = 0; /* without a takeover Android changed the volume */
      }
      /* With its UI up, Android does these itself. */
      if (pressed.volume_up && keys)
        volume(pair[0], 1);
      if (pressed.power && ours) {
        asleep = !asleep;
        power(pair[0], !asleep, backlight, screen.hz);
      } else if (pressed.power && keys) {
        power_key(pair[0]);
      }
    }
    /* Held, for when nothing else answers. Without a takeover Android's UI
     * only shows again, over a guest that stays. */
    if (held_since && now_ms() - held_since >= HOLD_MS) {
      printf("Volume Down\n");
      held_since = 0;
      if (ours) {
        end = END_VOLUME_DOWN;
        done = true;
      } else {
        hide(pair[0], &input, &floor_until);
        hidden = true;
        keys = false;
      }
    }
    if (fds[2].revents) {
      usleep(200000); /* a new node gets its name first, and then its owner */
      send_devices(pair[0], &input);
    }
    struct signalfd_siginfo info;
    const bool signalled =
        fds[1].revents &&
        read(signal_fd, &info, sizeof(info)) == (ssize_t)sizeof(info);
    if (signalled && info.ssi_signo == SIGUSR1) {
      send_mouse(pair[0]);
    } else if (signalled && info.ssi_signo == SIGUSR2) {
      char name[sizeof(d->request)];
      const enum request asked = take_request(name, sizeof(name));
      if (asked == NOTHING)
        continue;
      if (asked != TAKEOVER) {
        const char *said = ours && asked == SHOW_ON_MONITOR
                               ? "a takeover is on the phone's own screen"
                           : (shown || hidden) && !ours
                               ? place(pair[0], &input, &floor_until, &screen,
                                       &hidden, &keys, asked)
                               : SHOWN;
        answer("%s", shown ? said : "the desktop has no window yet");
        continue;
      }
      if (!ours && !*name && (hidden || screen.monitor)) /* on the phone's */
        place(pair[0], &input, &floor_until, &screen, &hidden, &keys, TAKEOVER);
      if (ours) {
        answer("refused: a takeover runs already");
      } else if (!*name) {
        if (takeover_allowed()) {
          answer("taking over, for the desktop that is shown");
          /* The takeover holds the panel's rate, and Android's limit for it may
           * have changed since the desktop was first shown. */
          struct screen_info now;
          if (screen_read(&now, 0))
            screen.hz = now.hz;
          const int level = take_over(NULL);
          if (level < 0) /* nothing was stopped */
            continue;
          backlight = level;
          ours = true;
          /* Android's way back takes half a minute: a desktop that restarts
           * gets the time it has in every other takeover. */
          send_fd(pair[0],
                  &(const struct control_message){.type = CONTROL_EMPTY,
                                                  .empty_ms = EMPTY_BOOTED_MS},
                  sizeof(struct control_message), -1);
          /* SurfaceFlinger turned the panel off and on, without its light,
           * and Android may have switched the touchscreen off on its way */
          power(pair[0], true, backlight, screen.hz);
          input_wake_touch(&input);
          keys = guest_keys(pair[0], &input, true);
        } else {
          answer("refused: it is not safe now, see " LOG);
        }
      } else {
        /* Only for the container whose desktop is shown: it restarts. */
        const pid_t init = container_pid(name);
        if (init <= 0 || ns_of(init) != d->owner.ns) {
          answer("refused: another guest's desktop is shown, end it first");
        } else if (!container_known(name) || !takeover_allowed()) {
          answer("refused: it is not safe now, see " LOG);
        } else {
          snprintf(d->request, sizeof(d->request), "%s", name);
          end = END_TAKEOVER;
          done = true;
        }
      }
    } else if (fds[1].revents) {
      end = END_STOPPED;
      done = true;
    }
    struct screen_message message;
    if (!fds[0].revents || done)
      continue;
    if (recv(pair[0], &message, sizeof(message), 0) !=
        (ssize_t)sizeof(message)) {
      done = true; /* the last window is gone, or the screen process is */
      continue;
    }
    if (message.type == SCREEN_GPU) {
      send_gpu(d, pair[0], message.pid);
      continue;
    }
    if (message.type == SCREEN_SETTING) {
      /* Turned by hand, it is meant to stay that way. */
      if (message.setting == CONTROL_TURN && !on_monitor() && auto_rotates() &&
          keep_setting(CONTROL_AUTO, 0))
        send_setting(pair[0], CONTROL_AUTO, 0);
      if (keep_setting(message.setting, message.value))
        send_setting(pair[0], message.setting, message.value);
      continue;
    }
    if (message.type == SCREEN_TILT) {
      tilted(pair[0], message.value);
      continue;
    }
    if (message.type == SCREEN_MENU) {
      floor_thread(pid, message.value != 0);
      if (!message.value)
        continue;
      const struct control_message there = {.type = CONTROL_MONITOR,
                                            .takeover = ours,
                                            .monitor =
                                                ours ? 0 : monitor_there()};
      send_fd(pair[0], &there, sizeof(there), -1);
      continue;
    }
    if (message.type == SCREEN_MOVE) {
      if (!ours && !hidden)
        printf("%s, from the menu\n",
               place(pair[0], &input, &floor_until, &screen, &hidden, &keys,
                     screen.monitor ? SHOW_ON_PHONE : SHOW_ON_MONITOR));
      continue;
    }
    if (message.type == SCREEN_LEAVE || message.type == SCREEN_UNPLUGGED) {
      printf(message.type == SCREEN_LEAVE ? "Back to Android, from the menu\n"
                                          : "the monitor is unplugged\n");
      if (ours) {
        end = END_VOLUME_DOWN; /* the same way back */
        done = true;
      } else if (!hidden) {
        hide(pair[0], &input, &floor_until);
        hidden = true;
        keys = false;
      }
      continue;
    }
    if (message.type == SCREEN_ACTIVE) {
      if (!hidden) {
        floor_hold("");
        floor_until = now_ms() + FLOOR_MS;
      }
      continue;
    }
    if (hidden) {
      shown = true;
      continue; /* only `zygone show` shows it again */
    }
    struct control_message show =
        show_on(&screen, booted ? booted->backlight : -1);
    input_close(&input); /* a grab must never outlive its descriptor */
    if (screen.monitor) {
      input_beside(&input);
    } else if (input_open(&input, true)) {
      show.touch_max_x = input.max_x;
      show.touch_max_y = input.max_y;
      show.touch_pressure = input.pressure;
    } else {
      fprintf(stderr, "no touch: there is no touchscreen, or no Volume Down "
                      "key to get it back with\n");
    }
    shown = true;
    printf("showing the guest%s, %dx%d at %d Hz, Android turned %d\n",
           screen.monitor ? " on a monitor" : "", screen.width, screen.height,
           screen.hz, screen.turn);
    if (!ours && !screen.monitor)
      rotation_hold(android_turn()); /* the phone may have turned meanwhile */
    backlight = show.backlight;
    if (!send_fd(pair[0], &show, sizeof(show),
                 screen.monitor ? -1 : input.touch))
      done = true;
    send_mouse(pair[0]);
    if (input.watch >= 0)
      send_devices(pair[0], &input);
    if (ours)
      input_wake_touch(&input);
    keys = !screen.monitor && guest_keys(pair[0], &input, ours);
  }
  floor_release("");
  if (asleep) {
    power(pair[0], true, backlight,
          screen.hz); /* or the way back would not be seen */
    usleep(500000);
  }
  input_close(&input);
  /* Its own way out, on the closed socket, puts Android's media volume back:
   * SIGTERM would kill it with the speaker still at the top. */
  close(pair[0]);
  if (!wait_child(pid, 20))
    end_child(pid);
  give_back_refresh_rate();
  monitor_release();
  if (!ours && end != END_TAKEOVER)
    rotation_release();
  if (ours && !booted) {
    give_back();
    rotation_release_wait(RESTORE_SECONDS); /* until Android's UI is up */
  }
  return end;
}

static void drain(int listen_fd) {
  /* By the clock: a desktop that tries again at once would use up a count. */
  const long long until = now_ms() + REST_SECONDS * 1000LL;
  while (now_ms() < until) {
    struct pollfd fd = {.fd = listen_fd, .events = POLLIN};
    if (poll(&fd, 1, 100) > 0) {
      const int client = accept4(listen_fd, NULL, NULL, SOCK_CLOEXEC);
      if (client >= 0)
        close(client);
    }
  }
}

/* Held for as long as zygone runs. Its content is the pid. */
static int take_lock(void) {
  if (mkdir(ZG_DIR, 0755) < 0 && errno != EEXIST) {
    perror(ZG_DIR);
    return -1;
  }
  chmod(ZG_DIR, 0755);
  const int fd = open(LOCK, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
  if (fd < 0) {
    perror(LOCK);
  } else if (flock(fd, LOCK_EX | LOCK_NB) == 0) {
    /* The last one's pid, which may be anybody's by now: until ours is in it,
     * running_pid() must not give that one our signals. */
    if (ftruncate(fd, 0) < 0)
      perror(LOCK);
    return fd;
  } else {
    fprintf(stderr, "zygone is already running, see 'zygone status'\n");
  }
  if (fd >= 0)
    close(fd);
  return -1;
}

static pid_t running_pid(void) {
  char text[16] = "";
  const int fd = open(LOCK, O_RDWR | O_CLOEXEC);
  if (fd < 0)
    return 0;
  const bool held = flock(fd, LOCK_EX | LOCK_NB) < 0;
  const ssize_t n = read(fd, text, sizeof(text) - 1);
  close(fd);
  return held && n > 0 ? atoi(text) : 0;
}

/* Clawd's splash, a client of our own, until the guest's desktop covers it.
 * again: the guest's connection ended, and whether it comes back is not ours to
 * know, so the splash waits for it rather than says it starts. */
static void show_splash(struct daemon *d, bool again) {
  char status[160];
  if (*d->container)
    snprintf(status, sizeof(status), "%s %s",
             again ? "Waiting for" : "Starting", d->container);
  else
    snprintf(status, sizeof(status), "Waiting for a desktop");
  if (d->splash > 0 && waitpid(d->splash, NULL, WNOHANG) == d->splash)
    d->splash = -1; /* it left when the desktop covered it */
  if (d->splash > 0 && !again)
    return;
  if (d->splash > 0) { /* still up from the start: it would say "Starting" */
    kill(d->splash, SIGKILL);
    waitpid(d->splash, NULL, 0);
  }
  d->splash = fork();
  if (d->splash == 0) {
    /* All of ours. It never execs, so O_CLOEXEC closes nothing: with the
     * watcher's pipe open here too, the watcher would not see us die, and with
     * the socket open, this would wait for ever to be let in. */
    close_from(3);
    sigprocmask(SIG_SETMASK, &blocked, NULL);
    _exit(clawd_run(HOST_SOCKET, BOOT_SECONDS, status));
  }
}

static void takeover_end(struct daemon *d) {
  if (d->splash > 0) {
    kill(d->splash, SIGKILL);
    waitpid(d->splash, NULL, 0);
    d->splash = -1;
  }
  give_back(); /* which stops the container first, if there is one */
  rotation_release_wait(RESTORE_SECONDS); /* held from before the takeover */
  d->taken = false;
  d->container[0] = '\0';
  d->init = -1;
  d->restarts = false;
}

/* Android's UI stops, Clawd shows, and a container named starts, or restarts,
 * with Zygone's folder bound into it. */
static void takeover_begin(struct daemon *d, const char *name) {
  if (!screen_read(&d->booted.screen, false)) {
    answer("refused: the screen's size could not be read");
    return;
  }
  if (*name && !container_known(name)) {
    answer("refused: there is no container '%s'", name);
    return;
  }
  if (!takeover_allowed()) {
    answer("refused: it is not safe now, see " LOG);
    return;
  }
  answer("taking over%s%s", *name ? " for " : "", name);
  if (*name)
    container_stop(name); /* a restart, if it ran: while Android is there */
  snprintf(d->container, sizeof(d->container), "%s", name);
  /* take_over() keeps the name until give_back(): d->container lives on. */
  d->booted.backlight = take_over(*d->container ? d->container : NULL);
  if (d->booted.backlight < 0) { /* nothing was stopped */
    d->container[0] = '\0';
    if (*name)
      container_start(name); /* but this one may have been, above */
    return;
  }
  d->taken = true;
  d->init = -1;
  show_splash(d, false);
  if (*name) {
    if (!container_start(name)) {
      takeover_end(d);
      return;
    }
    d->init = container_pid(name);
  }
}

/* A visit that ends during a takeover: the guest logged out, or it restarts. A
 * container whose init is another, or none yet, restarts: it is waited for,
 * and its new init remembered. The visit ends EMPTY_BOOTED_MS after the last
 * window, by when an init that shuts down is gone. */
static bool restarting(struct daemon *d) {
  if (d->restarts)
    return now_ms() - d->restarts_since < RESTART_SECONDS * 1000LL;
  if (!*d->container || container_pid(d->container) == d->init)
    return false;
  printf("'%s' restarts\n", d->container);
  d->init = -1;
  d->restarts = true;
  d->restarts_since = now_ms();
  return true;
}

static int serve(struct daemon *d) {
  struct input keys = {.touch = -1, .watch = -1};
  floor_recover(""); /* what a killed daemon left held */
  /* Held when the phone went down with a desktop shown: given back once
   * Android's UI is up, at boot or now. Nothing connects before that. */
  rotation_release_wait(RESTORE_AT_BOOT_SECONDS);
  monitor_release();
  long long idle_since = now_ms(), held_since = 0;
  for (bool stop = false; !stop;) {
    trim_log();
    keep_virgl(d);
    /* While a takeover waits for its guest, nobody else reads the keys. */
    if (d->taken && keys.key_count == 0)
      input_open(&keys, false);
    if (!d->taken && keys.key_count)
      input_close(&keys);
    struct pollfd fds[3 + MAX_KEYS] = {
        {.fd = d->guest.listen, .events = POLLIN},
        {.fd = d->signal_fd, .events = POLLIN},
        {.fd = d->virgl > 0 ? d->virgl_alive : -1}}; /* only that it ends */
    for (int i = 0; i < keys.key_count; i++)
      fds[3 + i] = (struct pollfd){.fd = keys.keys[i], .events = POLLIN};
    if (poll(fds, (nfds_t)(3 + keys.key_count), d->taken ? 1000 : -1) < 0 &&
        errno != EINTR)
      break;
    if (d->taken)
      takeover_tick(auto_rotates());
    if (d->splash > 0 && waitpid(d->splash, NULL, WNOHANG) == d->splash)
      d->splash = -1;
    for (int i = 0; i < keys.key_count; i++) {
      if (!fds[3 + i].revents)
        continue;
      const struct pressed pressed = input_pressed(&keys, i);
      if (pressed.volume_down)
        held_since = now_ms();
      if (pressed.volume_down_released)
        held_since = 0;
    }
    if (d->taken && held_since && now_ms() - held_since >= HOLD_MS) {
      printf("Volume Down\n");
      held_since = 0;
      takeover_end(d);
      continue;
    }
    if (d->taken && *d->container && d->init < 0 &&
        (d->init = container_pid(d->container)) > 0)
      d->restarts = false; /* back from a restart */
    if (d->taken && d->restarts &&
        now_ms() - d->restarts_since >= RESTART_SECONDS * 1000LL) {
      printf("'%s' did not come back in %d seconds\n", d->container,
             RESTART_SECONDS);
      takeover_end(d);
      continue;
    }
    if (d->taken && now_ms() - idle_since >= RESTART_SECONDS * 1000LL) {
      printf("nothing connected for %d seconds\n", RESTART_SECONDS);
      takeover_end(d);
      continue;
    }
    struct signalfd_siginfo info;
    if (fds[1].revents) {
      if (read(d->signal_fd, &info, sizeof(info)) != (ssize_t)sizeof(info) ||
          (info.ssi_signo != SIGUSR1 && info.ssi_signo != SIGUSR2))
        break;
      char name[sizeof(d->request)];
      if (info.ssi_signo == SIGUSR2 &&
          take_request(name, sizeof(name)) == TAKEOVER) {
        if (d->taken)
          answer("refused: a takeover runs already");
        else
          takeover_begin(d, name);
        idle_since = now_ms();
      } else if (info.ssi_signo == SIGUSR2) {
        answer("no desktop is waiting"); /* `zygone show` */
      }
      continue;
    }
    if (!fds[0].revents)
      continue;
    /* Started at boot, the daemon may hear a desktop before Android's UI is
     * there to show it on: the desktop waits in the queue until it is. */
    char booted[8] = "";
    if (!d->taken &&
        (RUN(booted, sizeof(booted), "getprop", "sys.boot_completed") != 0 ||
         strcmp(booted, "1") != 0)) {
      sleep(1);
      continue;
    }
    const int first = let_in(d);
    if (first < 0)
      continue;
    input_close(&keys); /* the visit opens them as it needs */
    const enum end end = visit(d, first);
    owner_release(&d->owner);
    d->let_count = 0;
    fflush(NULL);
    if (end == END_STOPPED)
      stop = true;
    else if (end == END_TAKEOVER) {
      takeover_begin(d, d->request);
      if (!d->taken)
        rotation_release(); /* refused: the visit kept it held for it */
    } else if (d->taken && (end != END_GUEST || !restarting(d)))
      takeover_end(d); /* Volume Down, a log out, or a failure */
    else if (d->taken)
      show_splash(d, true); /* it restarts, or has stopped for good */
    else if (end == END_VOLUME_DOWN || end == END_FAILED)
      drain(d->guest.listen); /* no desktop back at once, nor a loop */
    /* A visit that failed is in the log; the daemon goes on. */
    idle_since = now_ms(); /* after a takeover began, which takes a while */
  }
  input_close(&keys);
  if (d->taken)
    takeover_end(d);
  floor_recover(""); /* for its file: nothing is held any more */
  return 0;
}

/* `zygone daemon`, at boot or by hand. Without foreground the parent waits
 * until the files are there, and exits 0 or with the reason: the boot script
 * reads it, and a takeover needs them first. */
int session_daemon(bool foreground) {
  const pid_t running = running_pid();
  if (running) {
    printf("already running, pid %d\n", (int)running);
    return 0;
  }
  if (!check_ready(false))
    return 1;
  leave_app_groups();
  const int lock = take_lock(); /* which makes ZG_DIR, for the payload too */
  if (lock < 0 || !payload_unpack())
    return 1;
  int ready[2] = {-1, -1};
  if (!foreground) {
    if (pipe2(ready, O_CLOEXEC) < 0) {
      perror("pipe");
      return 1;
    }
    const pid_t child = fork();
    if (child < 0) {
      perror("fork");
      return 1;
    }
    if (child > 0) {
      close(lock); /* the child holds it now */
      close(ready[1]);
      char reason[200] = "";
      const ssize_t n = read(ready[0], reason, sizeof(reason) - 1);
      if (n == 2 && !memcmp(reason, "ok", 2)) {
        printf("running, pid %d, log in " LOG "\n", (int)child);
        return 0;
      }
      if (n <= 0)
        fprintf(stderr, "the daemon ended before its files were made\n");
      return 1; /* it said why itself, on the same standard error */
    }
    close(ready[0]);
    setsid();
    if (chdir("/") < 0)
      perror("/");
  }
  /* From here on others know our pid, and these would end us before serve()
   * reads them. */
  sigset_t signals;
  sigemptyset(&signals);
  sigaddset(&signals, SIGTERM);
  sigaddset(&signals, SIGINT);
  /* Not SIGHUP: leave_app_groups() keeps it blocked and unread, so a terminal
   * that hangs up, its app gone in a takeover, ends nothing. */
  sigaddset(&signals, SIGUSR1); /* a setting */
  sigaddset(&signals, SIGUSR2); /* `zygone show` or `zygone takeover` */
  sigprocmask(SIG_BLOCK, &signals, &blocked);
  struct daemon d = {.splash = -1, .init = -1};
  d.signal_fd = signalfd(-1, &signals, SFD_CLOEXEC);
  char pid[16];
  const int size = snprintf(pid, sizeof(pid), "%d\n", (int)getpid());
  if (ftruncate(lock, 0) < 0 || pwrite(lock, pid, (size_t)size, 0) != size)
    perror(LOCK);
  if (d.signal_fd < 0 || !make_files(&d.guest)) {
    if (d.signal_fd < 0)
      perror("signalfd");
    return 1;
  }
  /* Android ends what it runs out of memory for, and this is not to go. A
   * /proc file is written in place: write_file() would replace it. */
  const int oom = open("/proc/self/oom_score_adj", O_WRONLY | O_CLOEXEC);
  if (oom < 0 || write(oom, "-1000", 5) != 5)
    perror("warning: Android may end the daemon when short of memory");
  if (oom >= 0)
    close(oom);
  if (!foreground) {
    /* A crash that restarted the phone is in the last daemon's log. */
    if (rename(LOG, LOG ".old") < 0 && errno != ENOENT)
      perror("warning: the last log is not kept");
    const int log = open(LOG, LOG_FLAGS, 0600);
    const int null = open("/dev/null", O_RDWR | O_CLOEXEC);
    dup2(null, STDIN_FILENO);
    logging = dup2(log, STDOUT_FILENO) >= 0;
    dup2(log, STDERR_FILENO);
    if (write(ready[1], "ok", 2) != 2)
      perror("tell the caller");
    close(ready[1]);
  }
  printf("Zygone v" ZG_VERSION ", waiting for a desktop on " HOST_SOCKET
         ", which a container sees at " GUEST_SOCKET "\n");
  d.virgl = virgl_start(d.guest.virgl, false, &d.virgl_alive);
  const int status = serve(&d);
  if (d.virgl > 0)
    end_child(d.virgl);
  close_files(&d.guest);
  remove_files();
  unlink(PAYLOAD_JAR);
  unlink(PAYLOAD_LIB);
  unlink(PAYLOAD_VIRGL);
  unlink(PAYLOAD_SENSORS);
  if (!foreground)
    exit(status); /* the child: never back into `takeover` or `clawd` */
  return status;
}

/* Sends the daemon SIGUSR2 and prints what it answers: to stderr, and 1, when
 * that does not begin with yes. */
static int ask(pid_t pid, const char *yes, int seconds) {
  unlink(ANSWER);
  if (kill(pid, SIGUSR2) < 0) {
    perror("ask the daemon");
    return 1;
  }
  for (int i = 0; i < seconds * 10; i++) {
    char said[200] = "";
    FILE *file = fopen(ANSWER, "re");
    const bool got = file && fgets(said, sizeof(said), file);
    if (file)
      fclose(file);
    if (got) {
      const bool agreed = !strncmp(said, yes, strlen(yes));
      fputs(said, agreed ? stdout : stderr);
      return !agreed;
    }
    usleep(100000);
  }
  unlink(REQUEST); /* told that it failed, nobody expects a takeover later */
  fprintf(stderr, "the daemon did not answer in %d seconds, see " LOG "\n",
          seconds);
  return 1;
}

/* Asks the daemon, which is started first if it is not running. The answer
 * comes before Android's UI stops, which may take this terminal with it. */
int session_takeover(const char *container) {
  if (container &&
      (!*container || strchr(container, '/') || strlen(container) >= 120)) {
    cli_error("'%s' is not a container's name", container);
    return 2;
  }
  if (!running_pid() && session_daemon(false) != 0)
    return 1;
  const pid_t pid = running_pid();
  char line[160];
  const int size = snprintf(line, sizeof(line), "takeover%s%s\n",
                            container ? " " : "", container ? container : "");
  if (!pid || !write_file(REQUEST, line, (size_t)size, 0600)) {
    perror("ask the daemon");
    return 1;
  }
  return ask(pid, "taking over", 30);
}

/* Clawd, as a client of the daemon, like any program of the phone's. */
int session_clawd(int seconds) {
  if (!running_pid() && session_daemon(false) != 0)
    return 1;
  return clawd_run(HOST_SOCKET, seconds, NULL);
}

int session_stop(void) {
  const pid_t pid = running_pid();
  if (!pid) {
    printf("not running\n");
    return 0;
  }
  if (kill(pid, SIGTERM) < 0) {
    perror("stop");
    return 1;
  }
  for (int i = 0; i < STOP_SECONDS * 10; i++) {
    if (!running_pid()) {
      printf("stopped\n");
      return 0;
    }
    usleep(100000);
  }
  fprintf(stderr, "pid %d did not stop within %d seconds\n", (int)pid,
          STOP_SECONDS);
  return 1;
}

/* Keeps a number, and tells the running one to read it. -1: failed. */
static pid_t keep(const char *path, int number) {
  if (!keep_number(path, number))
    return -1;
  const pid_t pid = running_pid();
  if (pid && kill(pid, SIGUSR1) < 0) {
    perror("tell zygone");
    return -1;
  }
  return pid;
}

int session_show(const char *where) {
  char line[16];
  const int size = snprintf(line, sizeof(line), "%s\n", where ? where : "");
  const pid_t pid = running_pid();
  if (pid <= 0) {
    fprintf(stderr, "zygone is not running\n");
    return 1;
  }
  if (where && !write_file(REQUEST, line, (size_t)size, 0600)) {
    perror("ask the daemon");
    return 1;
  }
  if (!where)
    unlink(REQUEST); /* so the signal is read as a show */
  return ask(pid, SHOWN, 15);
}

int session_mouse(int percent) {
  const pid_t pid = keep(MOUSE, percent);
  if (pid >= 0)
    printf("mouse: %d%%%s\n", percent, pid ? "" : ", from the next start on");
  return pid < 0;
}

int session_rotate(int degrees) {
  /* It would turn away again. A monitor's turn is another one. */
  if (!on_monitor() && auto_rotates() && !keep_number(AUTO, 0))
    return 1;
  const pid_t pid = keep(TURN, degrees);
  if (pid >= 0)
    printf("rotate: %d%s\n", degrees, pid ? "" : ", from the next start on");
  return pid < 0;
}

int session_auto_rotate(bool on) {
  const pid_t pid = keep(AUTO, on);
  if (pid >= 0)
    printf("auto-rotate: %s%s\n", on ? "on" : "off",
           pid ? "" : ", from the next start on");
  return pid < 0;
}

int session_orientations(int barred) {
  const pid_t pid = keep(TURNS, barred);
  if (pid >= 0) {
    printf("orientations:");
    for (int i = 0; i < 4; i++)
      if (!(barred >> i & 1))
        printf(" %d", i * 90);
    printf("%s\n", pid ? "" : ", from the next start on");
  }
  return pid < 0;
}

int session_scale(int percent) {
  const pid_t pid = keep(ZOOM, percent);
  if (pid >= 0)
    printf("scale: %d%%%s\n", percent, pid ? "" : ", from the next start on");
  return pid < 0;
}

int session_refresh(int hz) {
  const pid_t pid = keep(REFRESH, hz);
  if (pid >= 0)
    printf("refresh: %d Hz in a takeover, if the panel has it%s\n", hz,
           pid ? "" : ", from the next start on");
  return pid < 0;
}

int session_touchpad(bool on) {
  const pid_t pid = keep(TOUCHPAD, on);
  if (pid >= 0)
    printf("touchpad: %s%s\n", on ? "on" : "off",
           pid ? "" : ", from the next start on");
  return pid < 0;
}

int session_status(void) {
  const pid_t pid = running_pid();
  if (pid)
    printf("running, pid %d, log in " LOG "\n", (int)pid);
  else
    printf("not running\n");
  return pid ? 0 : 1;
}
