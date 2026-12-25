/* Copyright (C) 2026 ravindu644 <droidcasts@protonmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "zygone.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/sysmacros.h>
#include <sys/wait.h>
#include <unistd.h>
#ifndef STATX_TYPE /* musl has it from 1.2.5 on */
#include <linux/stat.h>
#endif

void close_from(int first) {
  DIR *dir = opendir("/proc/self/fd");
  const struct dirent *entry;
  for (int fd = first; !dir && fd < 1024; fd++) /* a bare chroot has no /proc */
    close(fd);
  while (dir && (entry = readdir(dir))) {
    const int fd = atoi(entry->d_name);
    if (fd >= first && fd != dirfd(dir))
      close(fd);
  }
  if (dir)
    closedir(dir);
}

int run(char *out, size_t size, const char *const argv[]) {
  int pipe_fds[2];
  if (pipe2(pipe_fds, O_CLOEXEC) < 0)
    return -1;
  const pid_t pid = fork();
  if (pid == 0) {
    const int null = open("/dev/null", O_RDWR);
    dup2(null, STDIN_FILENO);
    dup2(null, STDERR_FILENO);
    dup2(out ? pipe_fds[1] : null, STDOUT_FILENO);
    close_from(3);
    /* What we ignore stays ignored across exec, and the watcher ignores
     * SIGTERM: `timeout` would then end nothing with it. */
    signal(SIGTERM, SIG_DFL);
    signal(SIGHUP, SIG_DFL);
    signal(SIGPIPE, SIG_DFL);
    sigset_t none;
    sigemptyset(&none);
    sigprocmask(SIG_SETMASK, &none, NULL);
    execvp(argv[0], (char *const *)argv);
    _exit(127);
  }
  close(pipe_fds[1]);
  size_t used = 0;
  char rest[512];
  for (;;) {
    /* Reads to the end even when out is full, or the program would block. */
    const bool fits = out && used + 1 < size;
    const ssize_t n = read(pipe_fds[0], fits ? out + used : rest,
                           fits ? size - used - 1 : sizeof(rest));
    if (n < 0 && errno == EINTR)
      continue;
    if (n <= 0)
      break;
    if (fits)
      used += (size_t)n;
  }
  close(pipe_fds[0]);
  if (out && size > 0) {
    while (used > 0 && out[used - 1] == '\n')
      used--;
    out[used] = '\0';
  }
  int status;
  if (pid < 0)
    return -1;
  while (waitpid(pid, &status, 0) < 0)
    if (errno != EINTR)
      return -1;
  return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

bool wait_child(pid_t pid, int tenths) {
  for (int i = 0; i < tenths; i++) {
    if (waitpid(pid, NULL, WNOHANG) != 0)
      return true;
    usleep(100000);
  }
  return false;
}

void end_child(pid_t pid) {
  kill(pid, SIGTERM);
  if (wait_child(pid, 20))
    return;
  kill(pid, SIGKILL);
  /* The kernel may hold it past that, as when it closes a file of a guest's
   * FUSE that does not answer. Android's UI does not wait for that: stopping
   * the container lets it go. */
  if (!wait_child(pid, 20))
    fprintf(stderr, "process %d does not end, and is left behind\n", (int)pid);
}

#define AID_SYSTEM 1000
#define AID_GRAPHICS 1003

bool become(uid_t id, const gid_t *groups, size_t count) {
  return setgroups(count, groups) == 0 && setresgid(id, id, id) == 0 &&
         setresuid(id, id, id) == 0;
}

void exec_java(int fds, const char *const argv[]) {
  const char *all[24] = {"app_process", "/"};
  int i = 0;
  for (; i < 21 && argv[i]; i++)
    all[2 + i] = argv[i];
  if (argv[i]) { /* cut short, the program would read the wrong values */
    fprintf(stderr, "app_process: too many arguments\n");
    _exit(127);
  }
  close_from(fds);
  sigset_t none;
  sigemptyset(&none);
  sigprocmask(SIG_SETMASK, &none, NULL);
  setenv("CLASSPATH", PAYLOAD_JAR, 1);
  const gid_t groups[] = {AID_GRAPHICS};
  if (!become(AID_SYSTEM, groups, 1)) {
    perror("become the system user");
    _exit(1);
  }
  execv("/system/bin/app_process", (char *const *)all);
  perror("app_process");
  _exit(127);
}

bool send_fd(int socket, const void *data, size_t size, int fd) {
  struct iovec iov = {(void *)data, size};
  union {
    char bytes[CMSG_SPACE(sizeof(int))];
    struct cmsghdr align;
  } control = {{0}};
  struct msghdr message = {.msg_iov = &iov, .msg_iovlen = 1};
  if (fd >= 0) {
    message.msg_control = &control;
    message.msg_controllen = sizeof(control);
    struct cmsghdr *header = CMSG_FIRSTHDR(&message);
    header->cmsg_level = SOL_SOCKET;
    header->cmsg_type = SCM_RIGHTS;
    header->cmsg_len = CMSG_LEN(sizeof(int));
    memcpy(CMSG_DATA(header), &fd, sizeof(fd));
  }
  if (sendmsg(socket, &message, MSG_NOSIGNAL) == (ssize_t)size)
    return true;
  /* The other end is gone, or has read nothing for so long that there is no
   * room. A message lost there, "hide" or a key, would leave the two in
   * different states, so both ends see the socket closed. */
  shutdown(socket, SHUT_RDWR);
  return false;
}

int receive_fd(int socket) {
  char byte;
  struct iovec iov = {&byte, 1};
  union {
    char bytes[CMSG_SPACE(sizeof(int))];
    struct cmsghdr align;
  } control;
  struct msghdr message = {.msg_iov = &iov,
                           .msg_iovlen = 1,
                           .msg_control = &control,
                           .msg_controllen = sizeof(control)};
  if (recvmsg(socket, &message, MSG_CMSG_CLOEXEC) != 1)
    return -1;
  const struct cmsghdr *header = CMSG_FIRSTHDR(&message);
  if (!header || header->cmsg_level != SOL_SOCKET ||
      header->cmsg_type != SCM_RIGHTS)
    return -1;
  int fd;
  memcpy(&fd, CMSG_DATA(header), sizeof(fd));
  return fd;
}

/* From what the kernel knows already. stat() asks a file's own file system, and
 * a guest may have made that with FUSE and never answer: root would wait there
 * for good, SIGKILL or not, and nobody would hear Volume Down. */
static bool is_device(int at, const char *name, dev_t device) {
  struct statx has = {0};
  return syscall(SYS_statx, at, name, AT_STATX_DONT_SYNC | AT_EMPTY_PATH,
                 STATX_TYPE, &has) == 0 &&
         S_ISCHR(has.stx_mode) &&
         makedev(has.stx_rdev_major, has.stx_rdev_minor) == device;
}

int borrow_device(pid_t pid, const char *device) {
  static int swapped; /* files that came in place of the device's */
  struct stat want;
  char path[64];
  int fd = -1;
  /* Before its files are looked at, so that they stay the same process's. */
  const int process = (int)syscall(SYS_pidfd_open, pid, 0);
  snprintf(path, sizeof(path), "/proc/%d/fd", (int)pid);
  DIR *files = process >= 0 && stat(device, &want) == 0 ? opendir(path) : NULL;
  const struct dirent *file;
  while (files && fd < 0 && swapped < 32 && (file = readdir(files))) {
    if (is_device(dirfd(files), file->d_name, want.st_rdev))
      fd = (int)syscall(SYS_pidfd_getfd, process, atoi(file->d_name), 0);
  }
  /* The guest may have put another file there meanwhile. That one stays open,
   * as close() asks its file system too, so a guest gets us to do that so many
   * times and no more. */
  if (fd >= 0 && !is_device(fd, "", want.st_rdev)) {
    if (++swapped == 32)
      printf("a guest swaps its files under us: no GPU file for anybody now\n");
    fd = -1;
  }
  if (files)
    closedir(files);
  if (process >= 0)
    close(process);
  return fd;
}

bool write_file(const char *path, const void *data, size_t size, mode_t mode) {
  unlink(path);
  const int fd =
      open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, mode);
  const bool ok = fd >= 0 && write(fd, data, size) == (ssize_t)size &&
                  fchmod(fd, mode) == 0;
  if (!ok)
    perror(path);
  if (fd >= 0)
    close(fd);
  return ok;
}

/* Into ROOT/zygone.monitor, a group of its own under a cgroup mount. "0" is
 * the writing process, in v1 and v2 alike. write_file() is no use here: it
 * unlinks and creates, which a cgroup file refuses. */
static void join_monitor(const char *root) {
  char path[256];
  snprintf(path, sizeof(path), "%s/zygone.monitor", root);
  mkdir(path, 0755);
  strncat(path, "/cgroup.procs", sizeof(path) - strlen(path) - 1);
  const int fd = open(path, O_WRONLY | O_CLOEXEC);
  if (fd < 0 || write(fd, "0", 1) != 1)
    fprintf(stderr, "warning: %s: %s\n", path, strerror(errno));
  if (fd >= 0)
    close(fd);
}

/* Where the hierarchy of a /proc/self/cgroup line is mounted: cgroup2 for no
 * controllers, else the v1 cgroup that has the first of them among its
 * options, as a whole word: "cpu" is not "cpuset". Whole lines, as an overlay's
 * options can run to thousands of bytes. */
static bool mount_of(const char *controllers, char *root, size_t size) {
  char first[64];
  snprintf(first, sizeof(first), "%.*s", (int)strcspn(controllers, ","),
           controllers);
  FILE *mounts = fopen("/proc/self/mounts", "re");
  char *line = NULL;
  size_t room = 0;
  bool found = false;
  while (!found && mounts && getline(&line, &room, mounts) > 0) {
    char *save = NULL;
    strtok_r(line, " ", &save); /* the device */
    const char *dir = strtok_r(NULL, " ", &save),
               *type = strtok_r(NULL, " ", &save);
    char *options = strtok_r(NULL, " ", &save);
    if (!dir || !type || !options)
      continue;
    if (!first[0]) {
      found = !strcmp(type, "cgroup2");
    } else if (!strcmp(type, "cgroup")) {
      for (char *o = strtok_r(options, ",", &save); o && !found;
           o = strtok_r(NULL, ",", &save))
        found = !strcmp(o, first);
    }
    if (found)
      snprintf(root, size, "%s", dir);
  }
  free(line);
  if (mounts)
    fclose(mounts);
  return found;
}

void leave_app_groups(void) {
  /* A terminal app that goes, in a takeover for one, hangs up its terminal.
   * Blocked, not ignored: an ignored signal stays so across exec, and would be
   * in the guest that zygone boots too. run() and exec_java() clear the mask
   * for what they start; the visit's signalfd leaves SIGHUP out. */
  sigset_t hangup;
  sigemptyset(&hangup);
  sigaddset(&hangup, SIGHUP);
  sigprocmask(SIG_BLOCK, &hangup, NULL);
  /* As Droidspaces' ds_cgroup_join_monitors(): "it must not sit in the
   * monitor's cgroup: that may be a terminal's, and go as a whole. LXC has a
   * monitor cgroup as well." Android kills an app by its group when it is
   * swiped away, stopped or reclaimed, and a root program the app started is
   * in that group too. */
  if (access("/sys/fs/cgroup/cgroup.procs", F_OK) == 0)
    join_monitor("/sys/fs/cgroup");
  /* Android 10 and 11 keep an app's group in cgroup v1, cpuacct or memory, and
   * later ones in memory as well on some phones: every hierarchy where an
   * app's uid_N still holds us. */
  FILE *groups = fopen("/proc/self/cgroup", "re");
  char line[512], root[256];
  while (groups && fgets(line, sizeof(line), groups)) {
    char *controllers = strchr(line, ':'),
         *path = controllers ? strchr(controllers + 1, ':') : NULL;
    if (!path || !strstr(path, "/uid_"))
      continue;
    *path = '\0';
    if (mount_of(controllers + 1, root, sizeof(root)))
      join_monitor(root);
  }
  if (groups)
    fclose(groups);
}
