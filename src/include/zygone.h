/* Copyright (C) 2026 ravindu644 <droidcasts@protonmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef ZG_ZYGONE_H
#define ZG_ZYGONE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

#define ZG_VERSION "2.0.0"
#define ZG_DIR "/data/local/zygone"

/* The terminal's colours, as Droidspaces has them */
#define C_RESET "\033[0m"
#define C_RED "\033[1;31m"
#define C_GREEN "\033[1;32m"
#define C_YELLOW "\033[1;33m"
#define C_BLUE "\033[1;34m"
#define C_CYAN "\033[1;36m"
#define C_DIM "\033[2m"
#define C_BOLD "\033[1m"

/* core/proc.c */
/* Runs a program and returns its exit status, -1 if it did not run. With out,
 * its standard output goes there as a string, cut to size, without the last
 * newline. */
int run(char *out, size_t size, const char *const argv[]);
#define RUN(out, size, ...)                                                    \
  run(out, size, (const char *const[]){__VA_ARGS__, NULL})
bool send_fd(int socket, const void *data, size_t size,
             int fd); /* fd may be -1 */
int receive_fd(int socket);
/* The same open file that process pid has of a device, or -1. */
int borrow_device(pid_t pid, const char *device);
bool write_file(const char *path, const void *data, size_t size, mode_t mode);
void close_from(int first);
/* Out of the groups Android kills an app by, so zygone does not go with the app
 * or terminal it was started from. Before anything is forked that stays. */
void leave_app_groups(void);

void end_child(pid_t pid); /* asks, and after 2 seconds no longer does */
/* Waits up to tenths of a second for it to end by itself. */
bool wait_child(pid_t pid, int tenths);
/* Root becomes that user, with these groups and no others. */
bool become(uid_t id, const gid_t *groups, size_t count);
/* In a child: becomes the system user, with only the first fds open, and runs a
 * class of our jar. SurfaceFlinger and servicemanager accept that user without
 * asking system_server, which may be gone. Does not return. */
void exec_java(int fds, const char *const argv[]);

/* core/payload.c */
bool payload_unpack(void);
extern const char *const PAYLOAD_JAR,
    *const PAYLOAD_LIB, *const PAYLOAD_VIRGL, *const PAYLOAD_SENSORS;

/* What a guest finds in Zygone's folder, as the daemon has it open. */
struct guest_fds {
  int listen, virgl, speaker, control;
};

/* target/container.c: the Droidspaces containers a takeover boots. */
bool container_known(const char *name); /* it is installed; says if it is not */
/* Its init as the phone sees it, -1 if it does not run, or 0 if Droidspaces
 * does not answer. */
pid_t container_pid(const char *name);
/* Starts it with Zygone's folder bound in. One that runs has to be stopped
 * before. With a limit: Android is gone by then, and must not wait for ever. */
bool container_start(const char *name);
void container_stop(const char *name);

/* session/owner.c: one PID namespace owns the screen at a time. The host and
 * its chroots are one, the init's; each Droidspaces container is another. */
struct owner {
  unsigned long long ns; /* 0: nobody owns it */
};
/* What ns_of() says of every process on a kernel without PID namespaces. No
 * real one has this inode: the first one's is 0xeffffffc, the rest are above.
 */
#define ONE_NS 1ULL
/* The inode of that process's PID namespace, 0 with errno if it cannot be
 * read. */
unsigned long long ns_of(pid_t pid);
/* May a client of that pid connect? The first one makes its namespace the
 * owner, the same namespace is welcome, any other is refused. ours: a child of
 * Zygone's own, let in without making or needing an owner. */
bool owner_admit(struct owner *owner, pid_t pid, bool ours);
void owner_release(struct owner *owner);

/* android/screen.c */
struct screen_info {
  int width, height, hz, width_mm, height_mm;
  int top;  /* lines that the camera sits in */
  int turn; /* how far Android has turned the panel clockwise: 0 to 270, or
             * -1 when it is not known */
  long long monitor; /* SurfaceFlinger's id of it, 0 for the phone's own */
};
/* That monitor if it is plugged in, otherwise the phone's own screen. The id
 * comes from the monitor's EDID and the port, the same each time. */
#define ANY_MONITOR -1
bool screen_read(struct screen_info *screen, long long monitor);
/* The monitor that is plugged in, or 0: one question, where the phone's own
 * screen takes three more. */
long long monitor_there(void);
int android_turn(void); /* how far Android has turned the panel now, or -1 */
/* Holds Android's rotation at turn while the guest is shown, and puts its
 * auto-rotate setting back as it was. Both need Android's UI up: release is
 * false without it, and release_wait() tries again each second meanwhile. */
void rotation_hold(int turn);
bool rotation_release(void);
void rotation_release_wait(int seconds);
/* While the desktop is on a monitor, which takes that from Android
 * (Monitor.java). Release gives it back, and needs Android's UI up. */
void monitor_take(long long monitor);
long long on_monitor(void); /* 0: it is not on one */
void monitor_release(void);
long long kept_monitor(const char *path); /* 0: none */
void keep_monitor(const char *path, long long monitor);

/* android/takeover.c */
bool takeover_allowed(void); /* false, and says why, when it is not safe */
/* Stops Android's UI, empties the phone's network of Android's rules, and
 * returns the backlight level it had. The way back, ours or the watcher's,
 * first stops container, if not NULL. -1, and nothing is stopped, when the
 * watcher could not be started. */
int take_over(const char *container);
void give_back(void);
/* Call it every couple of seconds in between. sensors: somebody wants them, and
 * from then on Android's sensor service runs by itself. */
void takeover_tick(bool sensors);

/* android/floor.c: holds the GPU at its top clock while the guest is in use,
 * as Android's own touch boosts do. root is "" on a phone. */
const char *floor_found(const char *root); /* its node, NULL if none */
void floor_hold(const char *root);         /* again every time; cheap */
void floor_release(const char *root);      /* what was there before */
/* The same, for a daemon that was killed while it held it. */
void floor_recover(const char *root);
/* The clock of whichever CPU thread runs on, while it runs. */
void floor_thread(int thread, bool hold);

/* input/input.c */
#define MAX_KEYS 8
#define MAX_DEVICES 16
struct input {
  int touch, max_x, max_y;       /* -1 for none */
  bool grabbed;                  /* touch is ours, and Android hears nothing */
  bool pressure;                 /* the touchscreen has ABS_MT_PRESSURE */
  int keys[MAX_KEYS], key_count; /* the phone's own buttons */
  /* While the guest has the phone's keys: for each grabbed button device with
   * other keys on it, a uinput copy that passes those to Android. -1 for
   * none. */
  int clones[MAX_KEYS];
  bool keys_taken;
  struct {
    char path[32];
    int fd;
  } devices[MAX_DEVICES];  /* keyboards, mice, touchpads and pens, grabbed */
  int device_count, watch; /* watch is readable when one comes or goes */
  uint64_t refused;        /* a bit for each device, said in the log already */
};
bool input_open(struct input *input, bool grab);
/* Without it, input_new_device() is never called for: input_open() asks for it
 * only with the touchscreen's grab. */
void input_watch(struct input *input);
/* Android switches a touchscreen or pen off when its screen goes off: Samsung's
 * kernels through device/enabled, mainline's through device/inhibited. In a
 * takeover Android is gone and would never switch it on: this does. */
void input_wake_touch(const struct input *input);
void input_close(struct input *input);
/* The volume keys and Power are the guest's: each button device is grabbed, and
 * what else it carries goes on to Android through a uinput copy. False, and
 * nothing taken, where a copy cannot be made. */
bool input_take_keys(struct input *input);
void input_give_keys(struct input *input);
/* Finds one keyboard, mouse, touchpad or pen that is new, and forgets those
 * that are gone. False when there is none. Call it again until then. */
struct touchpad; /* control.h's */
struct pen;
bool input_new_device(struct input *input, int *fd, bool *keyboard, bool *mouse,
                      struct touchpad *pad, struct pen *pen);
struct pressed {
  bool volume_up, volume_down, volume_down_released, power;
};
/* Reads keys[index]. What is not the guest's goes on to its copy, if any. */
struct pressed input_pressed(struct input *input,
                             int index); /* reads what is there */

/* session/virgl.c */
/* Starts the process that gives each program on the socket a server. *alive
 * can be read when it is gone. again: it was, a moment ago. -1 if it did not
 * start. */
pid_t virgl_start(int listen, bool again, int *alive);
/* The driver VirGL draws with, "gles", the phone's own, or "angle", Android's
 * OpenGL ES on Vulkan, and the GPU's name. NULL if neither starts. */
const char *virgl_driver(char *gpu, size_t size);

/* session/session.c */
void trim_log(void);                 /* begins it again when it is full */
int session_daemon(bool foreground); /* makes the files, and serves */
int session_takeover(const char *container); /* NULL: whatever connects */
int session_clawd(int seconds);              /* a client of the daemon */
int session_stop(void);
int session_status(void);
/* The guest again, after Back to Android. On "phone" or "monitor", or NULL. */
int session_show(const char *where);
int session_mouse(int percent);  /* keeps it, and tells the running one */
int session_touchpad(bool on);   /* the same */
int session_rotate(int degrees); /* the same: 0, 90, 180 or 270 */
int session_scale(int percent);  /* the same */
int session_refresh(int hz);     /* the same, for takeovers */
/* The same: a bit for each one left out, as in CONTROL_TURNS. */
int session_orientations(int barred);
int session_auto_rotate(bool on);

/* cli/check.c */
int check(void);
/* Before an action that draws: each thing Zygone cannot work without, tested
 * again. False, with one line for each that is missing, if any is. Without
 * screen, SurfaceFlinger is not asked for: at boot it is not there yet. */
bool check_ready(bool screen);

/* cli/options.c */
struct option; /* getopt.h's */
/* "[-] what went wrong", on standard error. */
void cli_error(const char *format, ...) __attribute__((format(printf, 1, 2)));
/* getopt_long returned '?' with opterr off: says which mistake it was. */
void cli_bad_option(char **argv, const struct option *options,
                    const char *optstring);
/* True for a command main knows; otherwise says the closest one. */
bool cli_known_command(const char *command, const char *const *commands);

#endif
