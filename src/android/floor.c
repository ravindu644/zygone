/* Copyright (C) 2026 ravindu644 <droidcasts@protonmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later */

/* GPU governors judge by load, and a desktop that just misses each refresh
 * loads a slow GPU about 60 %: enough for them to stay slow. Android does not
 * wait for them while someone uses the phone. Its touch boosts put a floor
 * under the clock, and MediaTek's libgui reports each app frame to GED. Neither
 * reaches a guest's desktop, so zygone puts the floor there itself, in the
 * node the vendor's own boost uses, and takes it away when the guest is still.
 */
#include "zygone.h"

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/syscall.h>
#include <unistd.h>

/* Only nodes seen working on a phone. top is the value, or the node that has
 * it. */
static const struct {
  const char *node, *top;
} floors[] = {
    /* MediaTek GED: an OPP index, 0 is the fastest. The limiter FPSGO uses,
     * under thermal's. */
    {"/sys/kernel/ged/hal/custom_boost_gpu_freq", "0"},
    {"/sys/class/kgsl/kgsl-3d0/min_clock_mhz",
     "/sys/class/kgsl/kgsl-3d0/max_clock_mhz"}, /* Qualcomm */
    {"/sys/kernel/gpu/gpu_min_clock",
     "/sys/kernel/gpu/gpu_max_clock"}, /* Exynos */
};

/* What was there before, for the next daemon if this one is killed: the node
 * stays at the top until a reboot, and that one would take it for what to give
 * back. Written when that changes, not at each hold. */
#define KEPT ZG_DIR "/floor"

static int held = -1; /* in floors[] */
static char before[32];
static bool kept;

static bool get(const char *root, const char *node, char *value, size_t size) {
  char path[256];
  snprintf(path, sizeof(path), "%s%s", root, node);
  const int fd = open(path, O_RDONLY | O_CLOEXEC);
  if (fd < 0)
    return false;
  const ssize_t got = read(fd, value, size - 1);
  close(fd);
  if (got <= 0)
    return false;
  value[got] = '\0';
  value[strcspn(value, "\n")] = '\0';
  return true;
}

static bool set(const char *root, const char *node, const char *value) {
  char path[256];
  snprintf(path, sizeof(path), "%s%s", root, node);
  const int fd = open(path, O_WRONLY | O_TRUNC | O_CLOEXEC);
  if (fd < 0)
    return false;
  const bool done = write(fd, value, strlen(value)) == (ssize_t)strlen(value);
  close(fd);
  return done;
}

const char *floor_found(const char *root) {
  char value[32];
  for (size_t i = 0; i < sizeof(floors) / sizeof(floors[0]); i++)
    if (get(root, floors[i].node, value, sizeof(value)))
      return floors[i].node;
  return NULL;
}

/* The top value of floors[i], read into value where a node has it, or NULL. */
static const char *top_of(const char *root, int i, char *value, size_t size) {
  const char *const top = floors[i].top;
  if (top[0] != '/')
    return top;
  return get(root, top, value, size) ? value : NULL;
}

static void keep(const char *root) {
  char path[256];
  snprintf(path, sizeof(path), "%s" KEPT, root);
  FILE *file = kept ? NULL : fopen(path, "we");
  if (file && fprintf(file, "%s %s\n", floors[held].node, before) > 0)
    kept = true;
  if (file)
    fclose(file);
}

void floor_recover(const char *root) {
  char path[256], node[64], value[32], now[32], most[32];
  snprintf(path, sizeof(path), "%s" KEPT, root);
  FILE *file = fopen(path, "re");
  if (!file)
    return;
  /* Only what still is at the top: after a reboot the kernel has begun anew,
   * perhaps another kernel, and the file is an old one. */
  if (fscanf(file, "%63s %31s", node, value) == 2)
    for (int i = 0; i < (int)(sizeof(floors) / sizeof(floors[0])); i++) {
      const char *const top = top_of(root, i, most, sizeof(most));
      if (!strcmp(node, floors[i].node) && top &&
          get(root, node, now, sizeof(now)) && !strcmp(now, top))
        set(root, node, value);
    }
  fclose(file);
  unlink(path);
  kept = false;
}

void floor_hold(const char *root) {
  static bool warned;
  const bool first = held < 0;
  char now[32];
  for (size_t i = 0; held < 0 && i < sizeof(floors) / sizeof(floors[0]); i++)
    if (get(root, floors[i].node, now, sizeof(now)))
      held = (int)i;
  if (held < 0)
    return;
  /* Written every time: the vendor's own boosts write the same node.
   * shortcut: the top clock, a lower floor would save power; tune it once
   * measured on more phones. */
  char most[32];
  const char *const value = top_of(root, held, most, sizeof(most));
  /* Already at the top is somebody else's boost, which ends without us. What
   * was there before it is given back, and as long as nobody knows that, the
   * node is left alone: a top given back would stay until a reboot. */
  const bool boosted = first && value && !strcmp(now, value);
  if (boosted && !before[0]) {
    held = -1;
    return;
  }
  if (first && !boosted) {
    kept = kept && !strcmp(before, now);
    snprintf(before, sizeof(before), "%s", now);
  }
  if (first)
    keep(root);
  if ((!value || !set(root, floors[held].node, value)) && !warned) {
    warned = true;
    fprintf(stderr, "could not hold the GPU's clock up in %s\n",
            floors[held].node);
  }
}

void floor_release(const char *root) {
  if (held < 0)
    return;
  set(root, floors[held].node, before);
  held = -1;
}

/* A CPU's governor judges by load too, and a tap on the menu is over before it
 * sees any: a Galaxy A16 drew it at 0.7 of 2.4 GHz, in twice the time. This
 * counts only while the thread runs, so a menu that nobody touches costs
 * nothing. */
void floor_thread(int thread, bool hold) {
  static bool warned;
  const struct { /* struct sched_attr: libcs have an older one, or none */
    uint32_t size, policy;
    uint64_t flags;
    int32_t nice;
    uint32_t priority;
    uint64_t deadline[3];
    uint32_t least, most;
  } clamp = {.size = sizeof(clamp),
             .flags = 0x08 | 0x10 | 0x20, /* keep all else, set least */
             .least = hold ? 1024 : 0};   /* of 1024: all there is */
  if (syscall(SYS_sched_setattr, thread, &clamp, 0) == 0 || warned)
    return;
  warned = true;
  fprintf(stderr, "the menu is drawn at whatever clock the CPU is at: %s\n",
          errno == E2BIG || errno == EINVAL || errno == EOPNOTSUPP
              ? "this kernel has no floor for it"
              : strerror(errno));
}
