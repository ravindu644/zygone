/* Copyright (C) 2026 ravindu644 <droidcasts@protonmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later */
/* VirGL, OpenGL for guests: a process of root's that takes each program that
 * connects and starts a server for it, which is not root's. A process of its
 * own, because the daemon is busy for a minute in a takeover, and Mesa ends a
 * program that nobody answers. It reads nothing that a guest sent. */
#include "zygone.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/signalfd.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

/* Programs that draw at the same time. Each server is some 50 to 100 MB, and
 * the next program waits until one ends. shortcut: one guest can hold them all,
 * count them by PID namespace when two guests that draw do not trust each
 * other. */
#define SERVERS 16
/* Each has a user of its own, so that one that a guest took over can neither
 * end nor read the others. Of Android's AID_OEM_RESERVED, 2900 to 2999, which
 * no app gets. */
#define FIRST_UID 2980

static pid_t servers[SERVERS]; /* 0: free */

const char *virgl_driver(char *gpu, size_t size) {
  if (RUN(gpu, size, PAYLOAD_VIRGL, "gles", "check") == 0)
    return "gles";
  return RUN(gpu, size, PAYLOAD_VIRGL, "angle", "check") == 0 ? "angle" : NULL;
}

/* In a child: the server, with the client as descriptor 3. */
static void become_server(int client, pid_t parent, uid_t uid,
                          const char *driver) {
  sigset_t none;
  sigemptyset(&none);
  sigprocmask(SIG_SETMASK, &none, NULL);
  /* Not the daemon's -1000: short of memory, this one may go. */
  const int oom = open("/proc/self/oom_score_adj", O_WRONLY | O_CLOEXEC);
  if (oom < 0 || write(oom, "0", 1) != 1)
    perror("virgl: oom_score_adj");
  const int null = open("/dev/null", O_RDWR | O_CLOEXEC);
  /* What it says goes to logcat: how much that is, the guest decides. */
  dup2(null, STDIN_FILENO);
  dup2(null, STDOUT_FILENO);
  if (client != 3)
    dup2(client, 3);
  else
    fcntl(client, F_SETFD, 0);
  close_from(4);
  if (!become(uid, NULL, 0) || prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) < 0 ||
      /* After become(), which clears it. */
      prctl(PR_SET_PDEATHSIG, SIGKILL) < 0 || getppid() != parent) {
    perror("virgl: a server below root");
    _exit(1);
  }
  dup2(STDIN_FILENO, STDERR_FILENO);
  execl(PAYLOAD_VIRGL, "zygone-virgl", driver, (char *)NULL);
  _exit(127);
}

static void ended(pid_t pid, int status) {
  for (int i = 0; i < SERVERS; i++)
    if (servers[i] == pid)
      servers[i] = 0;
  if (WIFSIGNALED(status))
    printf("virgl: server %d ended by signal %d, see logcat\n", (int)pid,
           WTERMSIG(status));
  else if (WEXITSTATUS(status))
    printf("virgl: server %d failed with %d, see logcat\n", (int)pid,
           WEXITSTATUS(status));
  else
    printf("virgl: server %d ended\n", (int)pid);
}

static int free_one(void) {
  for (int i = 0; i < SERVERS; i++)
    if (!servers[i])
      return i;
  return -1;
}

static void start(int listen) {
  /* Asked once, for the first program: at boot the GPU may not be there yet.
   * In a process of its own, as a driver that does not start may crash. */
  static const char *driver;
  char gpu[128];
  struct ucred peer = {0};
  socklen_t size = sizeof(peer);
  const pid_t parent = getpid();
  const int client = accept4(listen, NULL, NULL, SOCK_CLOEXEC);
  if (client < 0) {
    perror("virgl: accept");
    sleep(1); /* the same again otherwise, as fast as it can */
    return;
  }
  if (!driver && (driver = virgl_driver(gpu, sizeof(gpu))))
    printf("virgl: %s%s\n", gpu,
           strcmp(driver, "angle") ? ""
                                   : ", as the phone's own OpenGL ES driver "
                                     "does not start: see logcat");
  if (!driver) {
    printf("virgl: no OpenGL ES driver starts, see logcat\n");
    close(client);
    return;
  }
  const int slot = free_one();
  getsockopt(client, SOL_SOCKET, SO_PEERCRED, &peer, &size);
  const pid_t pid = fork();
  if (pid == 0)
    become_server(client, parent, (uid_t)(FIRST_UID + slot), driver);
  if (pid < 0) {
    perror("virgl: fork");
  } else {
    printf("virgl: server %d draws for pid %d\n", (int)pid, (int)peer.pid);
    servers[slot] = pid;
    if (free_one() < 0)
      printf("virgl: %d programs draw, the next one waits\n", SERVERS);
  }
  close(client);
}

pid_t virgl_start(int listen, bool again, int *alive) {
  int ends[2];
  const pid_t parent = getpid();
  if (pipe2(ends, O_CLOEXEC) < 0) {
    perror("virgl: pipe");
    return -1;
  }
  const pid_t pid = fork();
  if (pid != 0) {
    close(ends[1]);
    if (pid < 0) {
      perror("virgl: fork");
      close(ends[0]);
    } else
      *alive = ends[0];
    return pid;
  }
  /* Out of the way first: one of these may be 3 or 4 itself. */
  const int listen_copy = fcntl(listen, F_DUPFD, 10),
            alive_copy = fcntl(ends[1], F_DUPFD, 10);
  dup3(listen_copy, 3, O_CLOEXEC);
  dup3(alive_copy, 4, O_CLOEXEC);
  close_from(5); /* the daemon's lock is among them */
  sigset_t signals;
  sigemptyset(&signals);
  sigaddset(&signals, SIGTERM);
  sigaddset(&signals, SIGCHLD);
  sigprocmask(SIG_BLOCK, &signals, NULL);
  const int signal_fd = signalfd(-1, &signals, SFD_CLOEXEC);
  if (signal_fd < 0 || prctl(PR_SET_PDEATHSIG, SIGTERM) < 0 ||
      getppid() != parent)
    _exit(1);
  if (again)
    sleep(1); /* one that cannot run is not started in a loop */
  for (;;) {
    trim_log();
    struct pollfd fds[2] = {{.fd = signal_fd, .events = POLLIN},
                            {.fd = free_one() >= 0 ? 3 : -1, .events = POLLIN}};
    if (poll(fds, 2, -1) < 0)
      continue;
    struct signalfd_siginfo info;
    if (fds[0].revents) {
      if (read(signal_fd, &info, sizeof(info)) != (ssize_t)sizeof(info) ||
          info.ssi_signo == SIGTERM)
        _exit(0); /* and each server with it */
      int status;
      for (pid_t gone; (gone = waitpid(-1, &status, WNOHANG)) > 0;)
        ended(gone, status);
      continue;
    }
    if (fds[1].revents)
      start(3);
  }
}
