/* Copyright (C) 2026 ravindu644 <droidcasts@protonmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later */
/* Who owns the screen: a process in a PID namespace of its own, as in a
 * Droidspaces container, against this one's, as on the phone or in a chroot.
 * usage: owner */
#include "zygone.h"

#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static int failed;

static void expect(const char *what, bool got, bool want) {
  if (got == want)
    return;
  fprintf(stderr, "%s: got %d, wanted %d\n", what, got, want);
  failed = 1;
}

/* A process in a new PID namespace, as the phone sees its pid, or -1 where
 * this machine allows no user namespaces. It waits until it is killed. */
static pid_t elsewhere(pid_t *middle) {
  int pipe_fds[2];
  if (pipe(pipe_fds) < 0)
    return -1;
  *middle = fork();
  if (*middle == 0) {
    close(pipe_fds[0]);
    pid_t inside = -1;
    if (unshare(CLONE_NEWUSER | CLONE_NEWPID) == 0) {
      inside = fork(); /* the first child of the new namespace */
      if (inside == 0) {
        pause();
        _exit(0);
      }
    }
    if (write(pipe_fds[1], &inside, sizeof(inside)) != sizeof(inside))
      _exit(1);
    if (inside > 0)
      waitpid(inside, NULL, 0);
    _exit(0);
  }
  close(pipe_fds[1]);
  pid_t inside = -1;
  if (*middle < 0 ||
      read(pipe_fds[0], &inside, sizeof(inside)) != (ssize_t)sizeof(inside))
    inside = -1;
  close(pipe_fds[0]);
  return inside;
}

static bool put(const char *path, const char *text) {
  FILE *file = fopen(path, "w");
  if (!file)
    return false;
  const bool written = fputs(text, file) >= 0;
  return fclose(file) == 0 && written;
}

/* A kernel without CONFIG_PID_NS has no ns/pid in /proc. A child sees one like
 * that, made of plain files over its own /proc. */
static void without_pid_ns(void) {
  const pid_t child = fork();
  if (child == 0) {
    struct owner owner = {0};
    char users[40], groups[40]; /* or it may not write to its own tmpfs */
    snprintf(users, sizeof(users), "0 %d 1", (int)getuid());
    snprintf(groups, sizeof(groups), "0 %d 1", (int)getgid());
    if (unshare(CLONE_NEWUSER | CLONE_NEWNS) < 0 ||
        !put("/proc/self/uid_map", users) ||
        !put("/proc/self/setgroups", "deny") ||
        !put("/proc/self/gid_map", groups) ||
        mount("none", "/proc", "tmpfs", 0, NULL) < 0) {
      printf("no user namespaces here: a kernel without PID ones is skipped\n");
      fflush(stdout);
      _exit(0);
    }
    expect("the made up /proc is there",
           !mkdir("/proc/self", 0755) && !mkdir("/proc/self/ns", 0755) &&
               !mkdir("/proc/7", 0755) && !mkdir("/proc/8", 0755),
           true);
    expect("with no namespace to read at all, nobody is let in",
           owner_admit(&owner, 7, false), false);
    expect("ns/mnt is made", put("/proc/self/ns/mnt", ""), true);
    expect("without PID namespaces, the first client is let in",
           owner_admit(&owner, 7, false), true);
    expect("and so is any other", owner_admit(&owner, 8, false), true);
    expect("but not one that is gone", owner_admit(&owner, 9, false), false);
    expect("ns/pid is made", put("/proc/self/ns/pid", ""), true);
    owner_release(&owner);
    expect("with them, one that has none to read is not",
           owner_admit(&owner, 7, false), false);
    _exit(failed);
  }
  int status = 1;
  if (child < 0 || waitpid(child, &status, 0) != child || status != 0)
    failed = 1;
}

int main(void) {
  struct owner owner = {0};
  const pid_t me = getpid();

  expect("a pid that does not exist is not let in",
         owner_admit(&owner, 0, false), false);
  expect("and makes nobody the owner", owner.ns != 0, false);
  expect("the first client is let in", owner_admit(&owner, me, false), true);
  expect("and its namespace owns the screen", owner.ns == ns_of(me), true);
  expect("another of the same namespace is let in",
         owner_admit(&owner, getppid(), false), true);

  pid_t middle = -1;
  const pid_t other = elsewhere(&middle);
  if (other <= 0) {
    printf("no user namespaces here: the other guest's part is skipped\n");
  } else {
    expect("the other guest's namespace is another",
           ns_of(other) != ns_of(me) && ns_of(other) != 0, true);
    expect("the other guest is refused", owner_admit(&owner, other, false),
           false);
    expect("Zygone's own child is let in, from anywhere",
           owner_admit(&owner, other, true), true);
    expect("and the owner stays", owner.ns == ns_of(me), true);
    owner_release(&owner);
    expect("once released, the other guest is let in",
           owner_admit(&owner, other, false), true);
    expect("and now this one is refused", owner_admit(&owner, me, false),
           false);
    kill(other, SIGKILL);
  }
  if (middle > 0)
    waitpid(middle, NULL, 0);
  without_pid_ns();
  return failed;
}
