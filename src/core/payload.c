/* Copyright (C) 2026 ravindu644 <droidcasts@protonmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later */
/* The phone's side of the screen, packed into this file so that one file is all
 * there is. */
#include "zygone.h"

#include <elf.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

#define PACK(name, path)                                                       \
  __asm__(".section .rodata\n.balign 16\n.global " #name "\n" #name            \
          ":\n.incbin \"" path "\"\n.global " #name "_end\n" #name             \
          "_end:\n.previous\n");                                               \
  extern const unsigned char name[], name##_end[]

PACK(payload_jar, ZG_JAR);
PACK(payload_lib64, ZG_LIB64);
PACK(payload_lib32, ZG_LIB32);
PACK(payload_virgl64, ZG_VIRGL64);
PACK(payload_virgl32, ZG_VIRGL32);

const char *const PAYLOAD_JAR = ZG_DIR "/zygone.jar",
                  *const PAYLOAD_LIB = ZG_DIR "/libzygone.so",
                  *const PAYLOAD_VIRGL = ZG_DIR "/virgl-server";

bool payload_unpack(void) {
  /* app_process decides: some phones run 32-bit Android on a 64-bit kernel. */
  unsigned char ident[EI_NIDENT];
  const int fd = open("/system/bin/app_process", O_RDONLY | O_CLOEXEC);
  const bool read_ok =
      fd >= 0 && read(fd, ident, sizeof(ident)) == (ssize_t)sizeof(ident);
  if (fd >= 0)
    close(fd);
  if (!read_ok) {
    perror("/system/bin/app_process");
    return false;
  }
  const bool wide = ident[EI_CLASS] == ELFCLASS64;
  const unsigned char *lib = wide ? payload_lib64 : payload_lib32;
  const unsigned char *lib_end = wide ? payload_lib64_end : payload_lib32_end;
  const unsigned char *virgl = wide ? payload_virgl64 : payload_virgl32;
  const unsigned char *virgl_end =
      wide ? payload_virgl64_end : payload_virgl32_end;
  /* The screen process is not root and has to read these. Android refuses a jar
   * it could write. */
  return write_file(PAYLOAD_JAR, payload_jar,
                    (size_t)(payload_jar_end - payload_jar), 0444) &&
         write_file(PAYLOAD_LIB, lib, (size_t)(lib_end - lib), 0555) &&
         write_file(PAYLOAD_VIRGL, virgl, (size_t)(virgl_end - virgl), 0555);
}
