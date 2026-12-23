/* Copyright (C) 2026 ravindu644 <droidcasts@protonmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later */
/* Which guest owns the screen. Every Droidspaces container has a PID namespace
 * of its own, since its init is its PID 1; the phone and its chroots share the
 * init's. So a client's namespace says whose it is, and the first client's is
 * the owner until its last client is gone. */
#include "zygone.h"

#include <errno.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

/* Our own ns/pid is missing while ns/mnt, which every kernel has, is there: a
 * kernel built without CONFIG_PID_NS, as stock GKI ones are. All its processes
 * share one PID namespace, so there is no other guest to keep out. */
static bool one_ns(void) {
  struct stat st;
  return stat("/proc/self/ns/pid", &st) < 0 && errno == ENOENT &&
         stat("/proc/self/ns/mnt", &st) == 0;
}

unsigned long long ns_of(pid_t pid) {
  char path[40];
  struct stat st;
  if (pid <= 0) {
    errno = ESRCH;
    return 0;
  }
  snprintf(path, sizeof(path), "/proc/%d/ns/pid", (int)pid);
  if (stat(path, &st) == 0)
    return (unsigned long long)st.st_ino;
  const int error = errno;
  snprintf(path, sizeof(path), "/proc/%d", (int)pid);
  if (error == ENOENT && one_ns() && access(path, F_OK) == 0)
    return ONE_NS;
  errno = error; /* gone already, or not ours to read */
  return 0;
}

bool owner_admit(struct owner *owner, pid_t pid, bool ours) {
  if (ours)
    return true;
  const unsigned long long ns = ns_of(pid);
  if (!ns)
    return false; /* not let in blind */
  if (!owner->ns)
    owner->ns = ns;
  return ns == owner->ns;
}

void owner_release(struct owner *owner) { owner->ns = 0; }
