/* Copyright (C) 2026 ravindu644 <droidcasts@protonmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later */
/* The daemon without a phone: the real session.c in a folder of its own, with
 * a screen process that each test plays itself. usage: daemon FOLDER */
#include "guest_files.h"
#include "zygone.h"

#undef ZG_DIR
#undef HOST_DIR
#define ZG_DIR "."
#define HOST_DIR "./guest"

#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

/* A child that the kernel does not let go, SIGKILL or not. */
static pid_t held;
static pid_t reap(pid_t pid, int *status, int options) {
  if (held <= 0 || pid != held)
    return waitpid(pid, status, options);
  return options & WNOHANG ? 0 : pause();
}
#define waitpid reap

/* A container's root that puts a link in the place of a pipe just made. */
static const char *link_to;
static int make_pipe(const char *path, mode_t mode) {
  const int made = mkfifo(path, mode);
  return link_to && (unlink(path) < 0 || symlink(link_to, path) < 0) ? -1
                                                                     : made;
}
#define mkfifo make_pipe

/* app_process is one of the things only a phone has: see exec_java() below. To
 * become another user takes root. */
#define exec_java exec_real_java
#define become real_become
#include "../src/core/proc.c"
#undef exec_java
#undef become

/* A client that ends right after its namespace was read. */
static pid_t dying;
static bool admits(struct owner *owner, pid_t pid, bool ours) {
  const bool admitted = owner_admit(owner, pid, ours);
  if (dying > 0 && pid == dying) {
    kill(pid, SIGKILL);
    waitpid(pid, NULL, 0);
  }
  return admitted;
}
#define owner_admit admits
#include "../src/session/session.c"
#include "../src/session/virgl.c"

#include <sys/mman.h>

/* What only a phone has. */
#pragma GCC diagnostic ignored "-Wunused-parameter"
const char *const PAYLOAD_JAR = "", *const PAYLOAD_LIB = "",
                  *const PAYLOAD_VIRGL = "./virgl-server",
                  *const PAYLOAD_SENSORS = "";
bool become(uid_t id, const gid_t *groups, size_t count) { return true; }
bool payload_unpack(void) { return true; }
bool check_ready(bool screen) { return true; }
void cli_error(const char *format, ...) {}
int clawd_run(const char *path, int seconds, const char *status) { return 0; }
/* 5 while a monitor is plugged in, and the one kept as the last */
static long long *plugged, *last;
/* The fastest that Android lets the phone's panel run. */
static long long *limit;
bool screen_read(struct screen_info *screen, long long monitor) {
  *screen =
      *plugged && (monitor == ANY_MONITOR || monitor == *plugged)
          ? (struct screen_info){1920, 1080, 60, 530, 300, 0, 0, *plugged}
          : (struct screen_info){1080, 2340, (int)*limit, 70, 150, 0, 0, 0};
  return true;
}
long long monitor_there(void) { return *plugged; }
static long long taken;
void monitor_take(long long monitor) { taken = monitor; }
long long on_monitor(void) { return taken; }
void monitor_release(void) { taken = 0; }
long long kept_monitor(const char *path) { return *last; }
void keep_monitor(const char *path, long long monitor) { *last = monitor; }
int android_turn(void) { return 0; }
void rotation_hold(int turn) {}
bool rotation_release(void) { return true; }
void rotation_release_wait(int seconds) {}
bool takeover_allowed(void) { return true; }
int take_over(const char *container) { return 128; }
void give_back(void) {}
void takeover_tick(bool sensors) { (void)sensors; }
void floor_hold(const char *root) {}
void floor_release(const char *root) {}
void floor_recover(const char *root) {}
static int thread_floors; /* each hold and release is a digit */
void floor_thread(int thread, bool hold) {
  thread_floors = thread_floors * 10 + (thread > 0 && hold ? 1 : 2);
}
bool container_known(const char *name) { return true; }
pid_t container_pid(const char *name) { return -1; }
bool container_start(const char *name) { return true; }
void container_stop(const char *name) {}
bool input_open(struct input *input, bool grab) { return false; }
void input_watch(struct input *input) {}
void input_wake_touch(const struct input *input) {}
void input_close(struct input *input) {}
bool input_take_keys(struct input *input) { return true; }
bool input_new_device(struct input *input, int *fd, bool *keyboard, bool *mouse,
                      struct touchpad *pad, struct pen *pen) {
  return false;
}
struct pressed input_pressed(struct input *input, int index) {
  return (struct pressed){0};
}

/* The screen process: 4 is its end of the pair, as in start_screen(). */
static void (*play_screen)(void);
static int *said; /* what it has to tell, in shared memory */
void exec_java(int fds, const char *const argv[]) {
  close_from(fds);
  play_screen();
  _exit(0);
}

static bool hears(struct control_message *message) {
  return recv(4, message, sizeof(*message), 0) == (ssize_t)sizeof(*message);
}

static bool says(struct screen_message message) {
  return send(4, &message, sizeof(message), MSG_NOSIGNAL) > 0;
}

static int connected(void) {
  const struct sockaddr_un address = {.sun_family = AF_UNIX,
                                      .sun_path = HOST_SOCKET};
  const int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if (connect(fd, (const struct sockaddr *)&address, sizeof(address)) < 0)
    perror("connect");
  return fd;
}

/* A visit whose first client is this test, until the daemon ends it. */
static enum end visited(void (*screen)(void)) {
  struct daemon d = {.splash = -1, .init = -1};
  sigset_t signals;
  sigemptyset(&signals);
  sigaddset(&signals, SIGUSR2);
  sigprocmask(SIG_BLOCK, &signals, NULL);
  d.signal_fd = signalfd(-1, &signals, SFD_CLOEXEC);
  play_screen = screen;
  if (!make_files(&d.guest))
    return END_FAILED;
  const int client = connected(), first = let_in(&d);
  const enum end end = first < 0 ? END_FAILED : visit(&d, first);
  close(client);
  return end;
}

/* It asks for settings, reads no answer, and does not end by itself. */
static void deaf(void) {
  says((struct screen_message){.type = SCREEN_PICTURE});
  while (says((struct screen_message){
      .type = SCREEN_SETTING, .setting = CONTROL_ZOOM, .value = 125})) {
  }
  pause();
}
static bool deaf_screen(void) { return visited(deaf) == END_GUEST; }

static bool unkillable(void) {
  held = fork();
  if (held == 0) {
    pause();
    _exit(0);
  }
  end_child(held);
  return true;
}

/* It shows nothing until the visit ends. */
static void idle(void) {
  struct control_message message;
  while (hears(&message)) {
  }
}
static bool dead_owner(void) {
  struct daemon d = {.splash = -1, .init = -1, .signal_fd = -1};
  play_screen = idle;
  if (!make_files(&d.guest))
    return false;
  dying = fork();
  if (dying == 0) {
    connected();
    pause();
  }
  const int first = let_in(&d);
  return first < 0 || visit(&d, first) == END_GUEST;
}

/* Another guest is shown, and this one tries again and again: each refusal is a
 * line in the log, 20,000 of them some 1.6 MB. */
#define REFUSED 20000
static void patient(void) {
  while (*said < REFUSED)
    usleep(10000);
  sleep(1);
}
static bool log_flood(void) {
  struct daemon d = {.splash = -1, .init = -1, .signal_fd = -1};
  struct stat st = {0};
  play_screen = patient;
  if (!make_files(&d.guest))
    return false;
  connected();
  const int first = let_in(&d);
  const pid_t guest = fork();
  if (guest == 0) {
    for (; *said < REFUSED; ++*said)
      close(connected());
    _exit(0);
  }
  d.owner.ns = 1;
  const int out = dup(STDOUT_FILENO), log = open(LOG, LOG_FLAGS, 0600);
  dup2(log, STDOUT_FILENO);
  logging = true;
  visit(&d, first);
  fflush(stdout);
  dup2(out, STDOUT_FILENO);
  kill(guest, SIGKILL);
  fstat(log, &st);
  printf("%d refused, a log of %lld bytes\n", *said, (long long)st.st_size);
  return *said == REFUSED && st.st_size > 0 && st.st_size <= LOG_MOST + 4096;
}

/* Zoom in the menu, after four fingers made the touchscreen a touchpad, which
 * the daemon is not told. The kept one would undo it. */
static void zooms(void) {
  struct control_message message;
  says((struct screen_message){.type = SCREEN_PICTURE});
  while (hears(&message) && message.type != CONTROL_PIN) {
  }
  says((struct screen_message){
      .type = SCREEN_SETTING, .setting = CONTROL_ZOOM, .value = 125});
  shutdown(4, SHUT_WR); /* the daemon answers, and then ends the visit */
  while (hears(&message))
    *said += message.type == CONTROL_ZOOM && message.zoom == 125 ? 1 : 100;
}
static bool one_setting(void) {
  return keep_number(TOUCHPAD, 0) && visited(zooms) == END_GUEST && *said == 1;
}

/* The menu opens: whether it is told of a takeover. */
static bool told_takeover(bool takeover) {
  struct control_message message;
  says((struct screen_message){.type = SCREEN_MENU, .value = 1});
  while (hears(&message))
    if (message.type == CONTROL_MONITOR)
      return message.takeover == takeover;
  return false;
}
/* It opens with Android's UI there, and the way back is found. */
static void opens(void) {
  struct control_message message;
  says((struct screen_message){.type = SCREEN_PICTURE});
  while (hears(&message) && message.type != CONTROL_PIN)
    *said += message.type == CONTROL_HINTED ? message.hinted : 0;
  *said += told_takeover(false) ? 10 : 0;
  says((struct screen_message){.type = SCREEN_MENU}); /* gone again */
  says((struct screen_message){
      .type = SCREEN_SETTING, .setting = CONTROL_HINTED, .value = 1});
}
static bool hinted(void) {
  return !keep_setting(CONTROL_HINTED, 2) &&
         !keep_setting(CONTROL_HINTED, -1) && keep_setting(CONTROL_HINTED, 0) &&
         visited(opens) == END_GUEST && *said == 10 &&
         visited(opens) == END_GUEST && *said == 10 + 11 &&
         thread_floors == 1212;
}

/* Auto-rotate: the phone upside down, which is left out, then on its left side
 * twice; Turn right in the menu, which ends it; and the phone upright. */
static void tilts(void) {
  struct control_message message;
  says((struct screen_message){.type = SCREEN_PICTURE});
  while (hears(&message) && message.type != CONTROL_PIN) {
  }
  says((struct screen_message){.type = SCREEN_TILT, .value = 180});
  says((struct screen_message){.type = SCREEN_TILT, .value = 90});
  says((struct screen_message){.type = SCREEN_TILT, .value = 90});
  says((struct screen_message){
      .type = SCREEN_SETTING, .setting = CONTROL_TURN, .value = 270});
  says((struct screen_message){.type = SCREEN_TILT, .value = 0});
  shutdown(4, SHUT_WR);
  while (hears(&message))
    *said = *said * 1000 + (message.type == CONTROL_TURN   ? message.turn
                            : message.type == CONTROL_AUTO ? 1 + message.follow
                                                           : 999);
}
static bool by_the_phone(void) {
  return keep_number(AUTO, 1) && keep_number(TURNS, 1 << 2) &&
         visited(tilts) == END_GUEST && *said == 90001270;
}

/* The rest after Volume Down, with a desktop that tries again at once. */
static bool rests(void) {
  struct daemon d;
  if (!make_files(&d.guest))
    return false;
  const pid_t guest = fork();
  while (guest == 0)
    close(connected());
  const long long since = now_ms();
  drain(d.guest.listen);
  kill(guest, SIGKILL);
  return now_ms() - since >= REST_SECONDS * 1000LL;
}

/* The lock file has the last daemon's pid, which is another program's by now,
 * and this one has not written its own yet. */
static bool stale_pid(void) {
  return write_file(LOCK, "4242\n", 5, 0600) && take_lock() >= 0 &&
         running_pid() == 0;
}

/* The command says that it failed: the daemon must not find it later. */
static bool late_answer(void) {
  signal(SIGUSR2, SIG_IGN); /* this test is the daemon that does not answer */
  return write_file(REQUEST, "takeover\n", 9, 0600) &&
         ask(getpid(), "taking over", 0) == 1 && access(REQUEST, F_OK) < 0;
}

static bool folder_links(void) {
  struct guest_fds fds;
  struct stat st = {0};
  if (!write_file("./secret", "", 0, 0600))
    return false;
  link_to = "../secret";
  const bool made = make_files(&fds);
  link_to = NULL;
  return !made && stat("./secret", &st) == 0 && (st.st_mode & 0777) == 0600;
}

static bool folder_in_the_way(void) {
  static const struct {
    const char *path;
    mode_t mode;
  } files[] = {{HOST_DIR, 0755},
               {HOST_SOCKET, 0666},
               {HOST_VIRGL, 0666},
               {HOST_SPEAKER, 0666},
               {HOST_CONTROL, 0622}};
  struct guest_fds fds;
  struct stat st;
  remove_files();
  umask(077);
  if (mkdir(HOST_DIR, 0755) < 0 && errno != EEXIST)
    return false;
  if (mkdir(HOST_SPEAKER, 0755) < 0 || mkdir(HOST_SPEAKER "/x", 0755) < 0 ||
      !write_file(HOST_DIR "/env", "", 0, 0644) || !make_files(&fds) ||
      access(HOST_DIR "/env", F_OK) == 0)
    return false;
  for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); i++)
    if (stat(files[i].path, &st) < 0 || (st.st_mode & 0777) != files[i].mode)
      return false;
  return true;
}

/* `zygone takeover` for a desktop that is shown already. */
static void taken_over(void) {
  struct control_message message;
  says((struct screen_message){.type = SCREEN_PICTURE});
  while (hears(&message) && message.type != CONTROL_PIN) {
  }
  *limit = 60; /* since the desktop was shown */
  kill(getppid(), SIGUSR2);
  int given = 0;
  while (!*said && hears(&message)) {
    if (message.type == CONTROL_EMPTY)
      given = message.empty_ms;
    if (message.type == CONTROL_WAKE && message.hz == 60 &&
        message.refresh == 144)
      *said = given;
  }
  if (!told_takeover(true))
    *said = 0;
}
static bool time_to_restart(void) {
  return keep_setting(CONTROL_REFRESH, 144) &&
         !keep_setting(CONTROL_REFRESH, REFRESH_LEAST - 1) &&
         !keep_setting(CONTROL_REFRESH, REFRESH_MOST + 1) &&
         write_file(REQUEST, "takeover\n", 9, 0600) &&
         visited(taken_over) == END_GUEST && *said == EMPTY_BOOTED_MS;
}

/* It takes two seconds to start, and then counts the clients it is handed. */
#define CROWD 400
static void late(void) {
  struct control_message message;
  sleep(2);
  while (*said <= CROWD && hears(&message))
    *said += message.type == CONTROL_CLIENT;
}
static bool crowd(void) {
  struct daemon d = {.splash = -1, .init = -1, .signal_fd = -1};
  play_screen = late;
  if (!make_files(&d.guest))
    return false;
  const pid_t guest = fork();
  if (guest == 0) {
    for (int i = 0; i <= CROWD; i++)
      connected();
    pause();
  }
  visit(&d, let_in(&d));
  kill(guest, SIGKILL);
  printf("%d clients came through\n", *said);
  return *said == CROWD + 1;
}

/* The file of a device is found among a client's others. A FUSE that never
 * answers needs a machine that lets a test mount one, so it is not tried. */
static bool borrows(void) {
  int ready[2];
  char byte;
  if (pipe(ready) < 0)
    return false;
  const pid_t client = fork();
  if (client == 0) {
    open("/dev/zero", O_RDONLY | O_CLOEXEC);
    if (write(ready[1], "", 1) == 1)
      pause();
  }
  struct stat st = {0};
  const bool up = read(ready[0], &byte, 1) == 1;
  const int zero = borrow_device(client, "/dev/zero"), error = errno,
            full = borrow_device(client, "/dev/full");
  kill(client, SIGKILL);
  if (zero < 0 && (error == EPERM || error == ENOSYS))
    return true; /* a container that forbids it, or a kernel before 5.6 */
  return up && full < 0 && fstat(zero, &st) == 0 && S_ISCHR(st.st_mode) &&
         st.st_rdev == makedev(1, 5);
}

/* VirGL, whose server here gives back what it hears. */
static bool echoing(struct daemon *d) {
  static const char script[] = "#!/bin/sh\n[ \"$1\" = angle ] || exit 1\n"
                               "[ \"$2\" ] && exec echo ANGLE\n"
                               "exec cat <&3 >&3\n";
  *d = (struct daemon){.splash = -1, .init = -1, .signal_fd = -1};
  return write_file(PAYLOAD_VIRGL, script, sizeof(script) - 1, 0755) &&
         make_files(&d->guest);
}

static int program(void) {
  const struct sockaddr_un address = {.sun_family = AF_UNIX,
                                      .sun_path = HOST_VIRGL};
  const int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if (connect(fd, (const struct sockaddr *)&address, sizeof(address)) < 0)
    perror("connect");
  return fd;
}

static bool served(int fd, int ms) {
  struct pollfd answer = {.fd = fd, .events = POLLIN};
  char byte;
  send(fd, "x", 1, MSG_NOSIGNAL);
  return poll(&answer, 1, ms) == 1 && recv(fd, &byte, 1, 0) == 1;
}

/* Its server ended, after what it still had to say. */
static bool hung_up(int fd) {
  struct pollfd end = {.fd = fd, .events = POLLIN};
  char bytes[64];
  while (poll(&end, 1, 5000) == 1)
    if (recv(fd, bytes, sizeof(bytes), 0) <= 0)
      return true;
  return false;
}

static bool one_too_many(void) {
  struct daemon d;
  int programs[SERVERS + 1];
  if (!echoing(&d))
    return false;
  d.virgl = virgl_start(d.guest.virgl, false, &d.virgl_alive);
  for (int i = 0; i < 40; i++) /* these leave at once */
    close(program());
  const int silent = program();
  for (int i = 1; i < SERVERS; i++)
    if (!served(programs[i] = program(), 10000))
      return false;
  const int next = program();
  if (served(next, 500))
    return false;
  close(silent);
  if (!served(next, 10000))
    return false;
  end_child(d.virgl); /* `zygone stop`, with programs that draw */
  return hung_up(next) && hung_up(programs[1]);
}

/* The daemon waits for a desktop, for as long as it takes. */
static bool virgl_again(void) {
  struct daemon d;
  if (!echoing(&d))
    return false;
  const pid_t daemon = fork();
  if (daemon == 0) {
    d.virgl = virgl_start(d.guest.virgl, false, &d.virgl_alive);
    *said = d.virgl;
    _exit(serve(&d));
  }
  const int before = program();
  if (!served(before, 10000))
    return false;
  kill(*said, SIGKILL);
  if (!hung_up(before))
    return false;
  const int after = program();
  return served(after, 10000) && kill(daemon, 0) == 0;
}

/* It answers one client at a time, and ends as soon as the daemon lets go. */
static void answers(void) {
  struct pollfd fds[] = {{.fd = 4, .events = POLLIN},
                         {.fd = -1, .events = POLLIN}};
  char byte;
  while (poll(fds, 2, -1) > 0) {
    if (fds[0].revents && (fds[1].fd = receive_fd(4)) < 0)
      return;
    if (!fds[0].revents && recv(fds[1].fd, &byte, 1, 0) == 1)
      send(fds[1].fd, &byte, 1, MSG_NOSIGNAL);
    else if (!fds[0].revents)
      fds[1].fd = -1;
  }
}

/* `eglinfo`, and a program right after it. The daemon has not looked since the
 * first one left, so the second one's connection is what wakes it. */
static bool next_client(void) {
  static const char booted[] = "#!/bin/sh\necho 1\n";
  struct daemon d = {.splash = -1, .init = -1, .signal_fd = -1};
  play_screen = answers;
  if (!write_file("./getprop", booted, sizeof(booted) - 1, 0755) ||
      setenv("PATH", ".:/usr/bin:/bin", 1) < 0 || !make_files(&d.guest))
    return false;
  if (fork() == 0)
    _exit(serve(&d));
  const pid_t first = fork();
  if (first == 0)
    _exit(!served(connected(), 10000));
  int status;
  if (waitpid(first, &status, 0) != first || status != 0)
    return false;
  const int next = connected();
  struct pollfd end = {.fd = next, .events = POLLIN};
  return served(next, 10000) && poll(&end, 1, 1000) == 0;
}

/* The next time that the guest is shown is there, with that screen's own turn.
 */
static bool shows(long long monitor, int width, int turn) {
  struct control_message message;
  while (hears(&message))
    if (message.type == CONTROL_SHOW)
      return message.monitor == monitor && message.width == width &&
             message.turn == turn;
  return false;
}
static bool hides(void) {
  struct control_message message;
  while (hears(&message))
    if (message.type == CONTROL_HIDE)
      return true;
  return false;
}
static bool show_on_the(const char *where) { /* `zygone show`, "" as the app */
  return (*where ? write_file(REQUEST, where, strlen(where), 0600)
                 : unlink(REQUEST) == 0 || errno == ENOENT) &&
         kill(getppid(), SIGUSR2) == 0;
}
static bool leaves(int type) {
  says((struct screen_message){.type = type});
  return hides();
}
static void moves(void) {
  says((struct screen_message){.type = SCREEN_PICTURE});
  *said = shows(0, 1080, 90);
  *said = *said && show_on_the("monitor\n"); /* there is none: it stays */
  usleep(300000);
  *plugged = 5;
  *said = *said && show_on_the("monitor\n") && hides() && shows(5, 1920, 0) &&
          *last == 5;
  *plugged = 0;
  *said = *said && leaves(SCREEN_UNPLUGGED) && show_on_the("") &&
          shows(0, 1080, 90) && *last == 5;
  *plugged = 5; /* back in: it stays on the phone until it is moved */
  *said = *said && show_on_the("monitor\n") && hides() && shows(5, 1920, 0) &&
          leaves(SCREEN_LEAVE) && show_on_the("") && shows(5, 1920, 0);
  *said = *said && show_on_the("") && hides() && shows(0, 1080, 90) &&
          leaves(SCREEN_LEAVE) && show_on_the("") && shows(0, 1080, 90) &&
          *last == 0;
}
static bool moved(void) {
  return keep_number(TURN, 90) && visited(moves) == END_GUEST && *said &&
         !taken;
}
static void starts_there(void) {
  says((struct screen_message){.type = SCREEN_PICTURE});
  *said = shows(5, 1920, 0) && show_on_the("phone\n") && hides() &&
          shows(0, 1080, 90) && *last == 0;
}
static bool remembered(void) {
  *plugged = *last = 5;
  return visited(starts_there) == END_GUEST && *said;
}
/* A takeover stops what runs the monitor: the desktop comes to the phone. */
static void takeover_there(void) {
  struct control_message message;
  says((struct screen_message){.type = SCREEN_PICTURE});
  if (!shows(5, 1920, 0) || !show_on_the("takeover\n") || !hides() ||
      !shows(0, 1080, 90))
    return;
  while (!*said && hears(&message))
    *said = message.type == CONTROL_EMPTY && *last == 5;
}
static bool taken_from_monitor(void) {
  *plugged = *last = 5;
  return visited(takeover_there) == END_GUEST && *said;
}

static const struct {
  const char *name;
  bool (*passes)(void);
} tests[] = {
    {"a screen process that reads nothing does not hold the daemon",
     deaf_screen},
    {"a child that the kernel holds does not hold the daemon", unkillable},
    {"a client that ends while it is let in does not keep the screen",
     dead_owner},
    {"a client right after one that left without a window is served",
     next_client},
    {"a refused guest does not fill the phone with the log", log_flood},
    {"a setting from the menu brings back no other", one_setting},
    {"the menu is told of a takeover, what it need not say again is kept, and "
     "the clock is held up only while it is there",
     hinted},
    {"the phone turns the picture, until it is turned by hand", by_the_phone},
    {"nobody has the panel right after Volume Down", rests},
    {"a daemon that starts has no pid yet, not the last one's", stale_pid},
    {"a takeover that nobody answered does not happen later", late_answer},
    {"a link in the guest's folder changes no file of the phone", folder_links},
    {"a folder in the way of a pipe is moved aside, and the modes are right",
     folder_in_the_way},
    {"a takeover of a desktop that is shown gives it time to restart, and the "
     "panel's rate as it is by then",
     time_to_restart},
    {"a desktop moves to a monitor and back, also when that is unplugged",
     moved},
    {"the next one starts on the monitor it was moved to last", remembered},
    {"a takeover of a desktop on a monitor brings it to the phone first",
     taken_from_monitor},
    {"400 clients at its start wait for it, and none is lost", crowd},
    {"a client's file of a device is found, and no other is taken", borrows},
    {"one program more than VirGL has servers waits, and all end with it",
     one_too_many},
    {"VirGL's process is killed: its servers go, and the next one serves",
     virgl_again},
};

int main(int argc, char **argv) {
  int failed = 0;
  setvbuf(stdout, NULL, _IOLBF, 0);
  if (argc != 2 || (mkdir(argv[1], 0755) < 0 && errno != EEXIST) ||
      chdir(argv[1]) < 0)
    return 2;
  said = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS,
              -1, 0);
  plugged = (long long *)said + 1;
  limit = (long long *)said + 3;
  last = plugged + 1;
  for (size_t i = 0; i < sizeof(tests) / sizeof(tests[0]); i++) {
    int status = 0;
    *said = 0;
    *plugged = *last = 0;
    *limit = 90;
    const pid_t pid = fork();
    if (pid == 0) {
      setpgid(0, 0); /* so that what it started goes with it */
      alarm(60);     /* one that waits for good fails */
      _exit(!tests[i].passes());
    }
    waitpid(pid, &status, 0);
    kill(-pid, SIGKILL);
    if (status != 0) {
      printf("FAILED: %s%s\n", tests[i].name,
             WIFSIGNALED(status) ? ": it hung" : "");
      failed = 1;
    }
  }
  return failed;
}
