/*
 * Copyright 2026 LiberNT
 * SPDX-License-Identifier: MIT
 *
 * POSIX pieces freedreno uses, for the Windows build.
 */

#ifndef FREEDRENO_WIN32_COMPAT_H
#define FREEDRENO_WIN32_COMPAT_H

#include <errno.h>
#include <io.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/types.h>

#include "util/os_misc.h"
#include "util/os_time.h"
#include "util/u_string.h"

#ifndef _SSIZE_T_DEFINED
#define _SSIZE_T_DEFINED
typedef intptr_t ssize_t;
#endif

typedef int pid_t;

#ifndef O_CLOEXEC
#define O_CLOEXEC 0
#endif

#ifdef __cplusplus
extern "C" {
#endif

#ifndef CLOCK_MONOTONIC
typedef int clockid_t;
#define CLOCK_REALTIME 0
#define CLOCK_MONOTONIC 1

static inline int
clock_gettime(clockid_t clock, struct timespec *ts)
{
   if (clock == CLOCK_REALTIME)
      return timespec_get(ts, TIME_UTC) == TIME_UTC ? 0 : -1;

   int64_t ns = os_time_get_nano();
   ts->tv_sec = (time_t)(ns / 1000000000);
   ts->tv_nsec = (long)(ns % 1000000000);
   return 0;
}
#endif

static inline int
getpagesize(void)
{
   uint64_t size;

   return os_get_page_size(&size) ? (int)size : 4096;
}

static inline int
ftruncate(int fd, int64_t length)
{
   return _chsize_s(fd, length) ? -1 : 0;
}

static inline char *
strndup(const char *s, size_t n)
{
   size_t len = strnlen(s, n);
   char *copy = (char *)malloc(len + 1);
   if (copy) {
      memcpy(copy, s, len);
      copy[len] = '\0';
   }
   return copy;
}

static inline ssize_t
getline(char **line, size_t *size, FILE *stream)
{
   size_t used = 0;

   for (int c; (c = fgetc(stream)) != EOF;) {
      if (!*line || used + 2 > *size) {
         size_t larger = *size < 128 ? 256 : *size * 2;
         char *copy = (char *)realloc(*line, larger);
         if (!copy)
            return -1;
         *line = copy;
         *size = larger;
      }
      (*line)[used++] = (char)c;
      if (c == '\n')
         break;
   }
   if (!used)
      return -1;
   (*line)[used] = '\0';
   return (ssize_t)used;
}

#ifdef __cplusplus
}
#endif

#endif /* FREEDRENO_WIN32_COMPAT_H */
