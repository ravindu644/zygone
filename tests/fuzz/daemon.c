/* Copyright (C) 2026 ravindu644 <droidcasts@protonmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later */
/* What root reads from others: the whole of session.c's serve(), with its
 * visits and takeovers, whose every poll() lets the input do one thing. That is
 * a client that connects, a message of the screen process, which is not
 * trusted, a request file, a signal, a key, or time. What Android's programs
 * print is the input's too, so screen.c and container.c read anything.
 *
 * Nothing is run, killed or stopped: this file stands in for all of that. */
#include "../../src/include/zygone.h"

#include "../../src/include/guest_files.h"
#define FUZZ_DAEMON
#include "fuzz.h"

#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <poll.h>
#include <signal.h>
#include <string.h>
#include <sys/file.h>
#include <sys/signalfd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static FILE *nowhere;
#undef stdout
#undef stderr
#define stdout nowhere
#define stderr nowhere
#define printf(...) fprintf(nowhere, __VA_ARGS__)
#define perror(what) fprintf(nowhere, "%s\n", what)

/* The real ones, with their run() and ns_of() out of the way. */
#define run real_run
#include "../../src/core/proc.c"
#undef run
#define ns_of real_ns_of
#define owner_admit real_admit
#define owner_release real_release
#include "../../src/session/owner.c"
#undef ns_of
#undef owner_admit
#undef owner_release

#undef ZG_DIR
#undef HOST_DIR
#define ZG_DIR "zygone" /* in a folder of our own, LLVMFuzzerInitialize()'s */
#define HOST_DIR "zygone/guest"

/* The input */
static const uint8_t *next;
static size_t left;
static uint8_t byte(void) { return left ? left--, *next++ : 0; }

/* The phone: five processes, two guests and the host */
#define PIDS 6
static const pid_t pids[PIDS] = {0, 301, 302, 303, 304, 305};
static unsigned long long starts[PIDS];
static int connecting; /* whose connection is taken next */
static pid_t init = 304, forked = 4000;
static bool let[PIDS]; /* handed to the screen this visit */
static int screen = -1, signals = -1, keys = -1, plugs = -1, clients[32],
           client_count;

unsigned long long ns_of(pid_t pid) {
  for (int i = 1; i < PIDS; i++)
    if (pids[i] == pid && starts[i])
      return i < 3 ? 1 : i < 5 ? 2 : 3;
  return 0;
}

bool owner_admit(struct owner *owner, pid_t pid, bool ours) {
  const bool in =
      ours || (ns_of(pid) && (!owner->ns || owner->ns == ns_of(pid)));
  if (in && !ours)
    owner->ns = ns_of(pid);
  for (int i = 0; i < PIDS; i++)
    if (pids[i] == pid)
      let[i] |= in;
  return in;
}

void owner_release(struct owner *owner) {
  owner->ns = 0;
  memset(let, 0, sizeof(let));
}

static int its_pid(int fd, int level, int name, void *out, socklen_t *size) {
  (void)fd;
  (void)level;
  (void)name;
  (void)size;
  ((struct ucred *)out)->pid = pids[connecting];
  return 0;
}

int fuzz_borrow(pid_t pid, const char *device);
int fuzz_borrow(pid_t pid, const char *device) {
  (void)device;
  bool ours = false;
  for (int i = 1; i < PIDS; i++)
    ours |= pids[i] == pid && let[i];
  MUST(ours); /* never the GPU file of one that was not let in */
  return byte() & 1 ? -1 : open("/dev/null", O_RDWR | O_CLOEXEC);
}

/* The screen process: hears all that it is told, and holds it against what
 * control.h says of it. */
static void screen_hears(void) {
  struct control_message m;
  while (screen >= 0) {
    struct iovec iov = {&m, sizeof(m)};
    char control[CMSG_SPACE(4 * sizeof(int))];
    struct msghdr header = {.msg_iov = &iov,
                            .msg_iovlen = 1,
                            .msg_control = control,
                            .msg_controllen = sizeof(control)};
    const ssize_t size =
        recvmsg(screen, &header, MSG_DONTWAIT | MSG_CMSG_CLOEXEC);
    if (size <= 0) {
      if (size == 0) { /* the visit is over */
        close(screen);
        screen = -1;
      }
      return;
    }
    MUST(size == sizeof(m));
    int fd = -1;
    const struct cmsghdr *extra = CMSG_FIRSTHDR(&header);
    if (extra)
      memcpy(&fd, CMSG_DATA(extra), sizeof(fd));
    MUST(m.type != CONTROL_CLIENT || fd >= 0);
    MUST(m.type != CONTROL_MOUSE ||
         (m.speed >= MOUSE_LEAST && m.speed <= MOUSE_MOST));
    MUST(m.type != CONTROL_ZOOM ||
         (m.zoom >= ZOOM_LEAST && m.zoom <= ZOOM_MOST));
    MUST(m.type != CONTROL_TURN ||
         (m.turn >= 0 && m.turn < 360 && m.turn % 90 == 0));
    MUST(m.type != CONTROL_TURNS || (m.barred >= 0 && m.barred < TURNS_ALL));
    MUST(m.type != CONTROL_REFRESH ||
         (m.refresh >= REFRESH_LEAST && m.refresh <= REFRESH_MOST));
    MUST(m.type != CONTROL_BUTTON || (m.button >= 0 && m.button < 2000));
    close(fd);
  }
}

static void signal_comes(int number) {
  const struct signalfd_siginfo info = {.ssi_signo = (uint32_t)number};
  MUST(write(signals, &info, sizeof(info)) == sizeof(info));
}

static void connect_one(void) {
  struct sockaddr_un at = {.sun_family = AF_UNIX, .sun_path = "zygone/s"};
  connecting = byte() % PIDS;
  if (client_count == 32)
    close(clients[--client_count]);
  const int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
  connect(fd, (struct sockaddr *)&at, sizeof(at));
  clients[client_count++] = fd;
}

static void one_thing(void) {
  if (!left) {
    signal_comes(SIGTERM);
    return;
  }
  const uint8_t what = byte();
  switch (what % 14) {
  case 0:
  case 1:
    connect_one();
    break;
  case 2:
  case 3:
  case 4: { /* the screen says something, mostly in a type there is */
    int32_t words[8] = {byte() % 7 - 1};
    words[1] = pids[byte() % PIDS];
    words[2] = byte() % 18 - 1;
    words[3] = byte();
    if (what & 64)
      words[3] = (int32_t)((uint32_t)words[3] << (byte() % 32));
    if (what & 128)
      words[1] = (int32_t)((uint32_t)byte() << 24);
    const size_t size = what / 14 == 7 ? byte() % 32 : 16;
    if (screen >= 0)
      send(screen, words, size, MSG_NOSIGNAL | MSG_DONTWAIT);
    break;
  }
  case 5: /* it ends */
    if (screen >= 0 && byte() < 64)
      shutdown(screen, SHUT_RDWR);
    break;
  case 6:
    signal_comes(SIGUSR1);
    break;
  case 7:
  case 8: { /* `zygone takeover`, or somebody else's file of that name */
    char line[256];
    size_t size = byte();
    for (size_t i = 0; i < size; i++)
      line[i] = (char)byte();
    if (what & 32) {
      size = (size_t)snprintf(line, sizeof(line), "takeover%s\n",
                              what & 64 ? " debian" : "");
    }
    if (what & 128 || what & 32)
      write_file("zygone/request", line, size, 0600);
    signal_comes(SIGUSR2);
    break;
  }
  case 9:
    if (keys >= 0) {
      const uint8_t pressed = byte();
      (void)!write(keys, &pressed, 1);
    }
    break;
  case 10:
    shim_later(byte() * 40);
    break;
  case 11: /* a process ends, or another gets its number */
    starts[byte() % PIDS] = byte() % 4;
    break;
  case 12:
    init = byte() % 3 ? pids[byte() % PIDS] : 0;
    break;
  case 13:
    if (plugs >= 0)
      (void)!write(plugs, "", 1);
    break;
  }
}

static int its_poll(struct pollfd *fds, nfds_t count, int ms) {
  screen_hears();
  one_thing();
  const int ready = poll(fds, count, 0);
  if (!ready && ms > 0)
    shim_later(ms);
  screen_hears();
  return ready;
}

/* Android's programs */
#define UPRIGHT                                                                \
  "mOverrideDisplayInfo=DisplayInfo{, rotation 1, mode 2, {id=2, width=9, "    \
  "height=9, fps=90.0} mDisplayModeSpecs={primary=physical: (0.0 144.0) "      \
  "render: (0.0 60.0)"
#define ODD                                                                    \
  "primaryRefreshRateRange=[0 120] , mode 1, {id=1, width=3, height=4, "       \
  "fps=1e300, {id=1, width=3, height=4, fps=nan"
/* A monitor, whole and cut short */
#define THERE                                                                  \
  "DisplayDeviceInfo{\"HDMI Screen\": uniqueId=\"local:7\", 1920 x 1080, "     \
  "modeId 5, supportedModes [{id=5, width=1920, height=1080, fps=60.0}], "     \
  "density 320, 90.0 x 90.0 dpi, type EXTERNAL}\nmCurrentLayerStack=2\n"       \
  "mCurrentOrientation=1\nmCurrentLayerStackRect=Rect(0, 0 - 1080, 2340)\n"    \
  "mCurrentDisplayRect=Rect(710, 0 - 1210, 1080)\n"
int run(char *out, size_t size, const char *const argv[]) {
  const bool shell = !strcmp(argv[0], "sh");
  static const char *const says[] = {"Physical size: 1080x2340",
                                     "Physical size: 1x1",
                                     UPRIGHT,
                                     ODD,
                                     "Physical density: 420",
                                     "304",
                                     "1",
                                     "null",
                                     "-2147483648",
                                     "99999999999999999999x9",
                                     "DisplayCutout{insets=Rect(0, 99",
                                     ""};
  if (!out)
    return byte() < 230 ? 0 : 1;
  MUST(size > 0);
  size_t used = 0;
  const uint8_t which = byte();
  if (!strcmp(argv[0], "getprop")) {
    snprintf(out, size, "%s", which < 240 ? "1" : "0");
  } else if (strstr(argv[0], "droidspaces")) {
    snprintf(out, size, "%d", (int)init);
  } else if (shell && strstr(argv[2], "ZG_MONITOR") && which < 200) {
    snprintf(out, size, "%.*s", which < 120 ? 1000 : which * 2, THERE);
  } else if (which < 150) { /* what it should say, near enough */
    const bool wm = !strcmp(argv[0], "wm");
    snprintf(out, size, "%s",
             says[wm      ? strcmp(argv[1], "size") ? 4 : which % 2
                  : shell ? strstr(argv[2], "awk") ? 2 + which % 2 : 10
                          : 6]);
  } else if (which < 220) {
    snprintf(out, size, "%s", says[which % 12]);
  } else {
    for (used = 0; used + 1 < size && used < (size_t)(which - 220) * 8; used++)
      out[used] = (char)byte();
    out[used] = '\0';
  }
  return which == 255 ? -1 : 0;
}

/* /proc/PID/stat, whose second word a guest chooses. */
static FILE *its_open(const char *path, const char *how) {
  static const char *const names[] = {"kwin", "a) S 1 (b", "", "((((", ") ) )"};
  static char text[600];
  int pid;
  if (sscanf(path, "/proc/%d/stat", &pid) != 1)
    return fopen(strstr(path, "container.config") ? "zygone/config" : path,
                 how);
  for (int i = 1; i < PIDS; i++)
    if (pids[i] == pid && starts[i]) {
      snprintf(text, sizeof(text),
               "%d (%s) S 1 1 1 0 -1 4194560 1 0 0 0 0 0 0 0 20 0 1 0 %llu %d",
               pid, names[i % 5], starts[i], INT32_MAX);
      return fmemopen(text, strlen(text), "r");
    }
  errno = ENOENT;
  return NULL;
}

static int its_pair(int domain, int type, int protocol, int *pair) {
  MUST(socketpair(domain, type, protocol, pair) == 0);
  if (screen >= 0)
    close(screen);
  screen = fcntl(pair[1], F_DUPFD_CLOEXEC, 0);
  return 0;
}

static pid_t its_fork(void) { return byte() == 0xff ? -1 : ++forked; }
static int its_kill(pid_t pid, int signal) {
  MUST(pid > 0); /* 0 and -1 are whole groups */
  return signal == 0 && pid != init ? -1 : 0;
}
static pid_t its_wait(pid_t pid, int *status, int how) {
  if (status)
    *status = 0;
  return how == WNOHANG && byte() & 1 ? 0 : pid;
}

/* The rest of the program */
const char *const PAYLOAD_JAR = "jar", *const PAYLOAD_LIB = "lib",
                  *const PAYLOAD_VIRGL = "virgl",
                  *const PAYLOAD_SENSORS = "sensors";
bool payload_unpack(void) { return true; }
bool check_ready(bool with) { return !with || byte() < 240; }
bool takeover_allowed(void) { return byte() < 200; }
int take_over(const char *name) { return name ? 100 : -1; }
void give_back(void) {}
void takeover_tick(bool sensors) { (void)sensors; }
pid_t virgl_start(int listen, bool again, int *alive) {
  (void)listen, (void)again, (void)alive;
  return -1;
}
void floor_hold(const char *root) { (void)root; }
void floor_release(const char *root) { (void)root; }
void floor_recover(const char *root) { (void)root; }
void floor_thread(int thread, bool hold) { (void)thread, (void)hold; }
void input_wake_touch(const struct input *input) { (void)input; }
int clawd_run(const char *path, int seconds, const char *status);
int clawd_run(const char *path, int seconds, const char *status) {
  (void)path, (void)seconds, (void)status;
  return 0;
}

bool input_open(struct input *input, bool grab) {
  int ends[2];
  memset(input, 0, sizeof(*input));
  input->touch = input->watch = -1;
  if (byte() > 240)
    return false;
  close(keys);
  close(plugs);
  MUST(pipe2(ends, O_CLOEXEC | O_NONBLOCK) == 0);
  input->keys[input->key_count++] = ends[0];
  keys = ends[1];
  MUST(pipe2(ends, O_CLOEXEC | O_NONBLOCK) == 0);
  input->watch = ends[0];
  plugs = ends[1];
  input->touch = grab ? open("/dev/null", O_RDWR | O_CLOEXEC) : -1;
  return true;
}

void input_watch(struct input *input) {
  (void)input; /* input_open() above makes one each time */
}

void input_close(struct input *input) {
  if (input->key_count) {
    close(input->keys[0]);
    close(input->watch);
    close(input->touch);
  }
  memset(input, 0, sizeof(*input));
  input->touch = input->watch = -1;
}

bool input_take_keys(struct input *input) { return input->key_count > 0; }

bool input_new_device(struct input *input, int *fd, bool *keyboard, bool *mouse,
                      struct touchpad *pad, struct pen *pen) {
  char some[8];
  if (read(input->watch, some, sizeof(some)) <= 0)
    return false;
  *fd = -1;
  *keyboard = *mouse = true;
  *pad = (struct touchpad){0};
  *pen = (struct pen){0};
  return true;
}

struct pressed input_pressed(struct input *input, int index) {
  uint8_t what = 0;
  (void)!read(input->keys[index], &what, 1);
  return (struct pressed){what & 1, what & 2, what & 4, what & 8};
}

#define poll(fds, count, ms) its_poll(fds, count, ms)
#define clock_gettime(clock, now) fuzz_clock(clock, now)
#define usleep(us) shim_later((us) / 1000)
#define sleep(s) shim_later((s) * 1000)
#define fork() its_fork()
#define kill(pid, signal) its_kill(pid, signal)
#define waitpid(pid, status, how) its_wait(pid, status, how)
#define fopen(path, how) its_open(path, how)
#define getsockopt(a, b, c, d, e) its_pid(a, b, c, d, e)
#define socketpair(a, b, c, d) its_pair(a, b, c, d)
#define borrow_device fuzz_borrow
#define now_ms daemon_ms /* the server has one too */
#include "../../src/android/screen.c"
#include "../../src/cli/options.c"
#include "../../src/session/session.c"
#include "../../src/target/container.c"
#undef poll
#undef fork
#undef kill
#undef fopen
#undef socketpair

/* A command line, as main() reads it. */
static void command(void) {
  static const struct option options[] = {{"name", required_argument, 0, 'n'},
                                          {"foreground", no_argument, 0, 'f'},
                                          {"help", no_argument, 0, 'h'},
                                          {0, 0, 0, 0}};
  static const char *const commands[] = {"takeover", "daemon", "stop",  "show",
                                         "status",   "clawd",  "mouse", NULL};
  char words[4][100], *argv[6] = {(char *)"zygone"};
  int argc = 1, option;
  while (argc < 5 && left) {
    size_t used = 0;
    for (char c; used < 99 && left && (c = (char)byte()); used++)
      words[argc - 1][used] = c;
    words[argc - 1][used] = '\0';
    argv[argc] = words[argc - 1];
    argc++;
  }
  optind = 0;
  opterr = 0;
  while ((option = getopt_long(argc, argv, ":n:fh", options, NULL)) != -1)
    if (option == '?' || option == ':') {
      cli_bad_option(argv, options, ":n:fh");
      return;
    }
  if (optind < argc)
    cli_known_command(argv[optind], commands);
}

int LLVMFuzzerInitialize(int *argc, char ***argv);
int LLVMFuzzerInitialize(int *argc, char ***argv) {
  (void)argc;
  (void)argv;
  signal(SIGPIPE, SIG_IGN);
  nowhere = fopen("/dev/null", "we");
  return 0;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  static char folder[] = "/tmp/zygone-fuzz.XXXXXX";
  static bool made;
  if (!made) /* now, as libFuzzer has read what it needs from here */
    MUST(mkdtemp(folder) && (made = true));
  next = data;
  left = size;
  const uint8_t kind = byte();
  if (kind >= 0xf0) {
    command();
    return 0;
  }
  const int back = open(".", O_PATH | O_CLOEXEC);
  MUST(chdir(folder) == 0);
  mkdir("zygone", 0700);
  const int before = shim_open_files(false);
  shim_begin(0);
  unlink("zygone/s");
  for (int i = 0; i < 2; i++) { /* the monitor's, and then the phone's */
    monitor_take(!i);
    const char *const kept_ones[] = {MOUSE,  TOUCHPAD, TURN,     ZOOM,  BUTTON,
                                     CUTOUT, REQUEST,  ROTATION, TURNS, AUTO};
    for (int j = 0; j < 10; j++)
      unlink(kept_ones[j]);
  }
  keep_monitor(MONITOR, kind & 8 ? 7 : 0);
  write_file("zygone/config", "net_mode=host\nx\n", kind & 1 ? 16 : 2, 0600);
  if (kind & 2)
    write_file(ROTATION, "1 null\n", kind & 4 ? 7 : 2, 0600);
  for (int i = 1; i < PIDS; i++)
    starts[i] = 1;
  init = 304;
  struct sockaddr_un at = {.sun_family = AF_UNIX, .sun_path = "zygone/s"};
  int ends[2];
  struct daemon d = {.splash = -1, .init = -1};
  d.guest.listen = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  MUST(bind(d.guest.listen, (struct sockaddr *)&at, sizeof(at)) == 0 &&
       listen(d.guest.listen, 64) == 0);
  fcntl(d.guest.listen, F_SETFL, O_NONBLOCK);
  d.guest.virgl = d.guest.speaker = d.guest.control = -1;
  MUST(pipe2(ends, O_CLOEXEC) == 0);
  d.signal_fd = ends[0];
  signals = ends[1];
  serve(&d);
  close(ends[0]);
  close(ends[1]);
  close(d.guest.listen);
  while (client_count)
    close(clients[--client_count]);
  close(keys);
  close(plugs);
  close(screen);
  keys = plugs = screen = -1;
  shim_end();
  MUST(shim_open_files(false) == before || shim_open_files(true) < 0);
  MUST(fchdir(back) == 0);
  close(back);
  return 0;
}
