/*
 * Copyright 2026 LiberNT
 * SPDX-License-Identifier: MIT
 *
 * The kernel driver maps every buffer when it creates it, and hands the
 * address out as the buffer's map offset.
 */

#ifndef FREEDRENO_COMPAT_SYS_MMAN_H
#define FREEDRENO_COMPAT_SYS_MMAN_H

#include <stddef.h>
#include <stdint.h>

#define PROT_NONE 0x0
#define PROT_READ 0x1
#define PROT_WRITE 0x2
#define MAP_SHARED 0x01
#define MAP_PRIVATE 0x02
#define MAP_FIXED 0x10
#define MAP_ANONYMOUS 0x20
#define MAP_FAILED ((void *)-1)

static inline void *
mmap(void *addr, size_t length, int prot, int flags, int fd, uint64_t offset)
{
   return offset ? (void *)(uintptr_t)offset : MAP_FAILED;
}

static inline int
munmap(void *addr, size_t length)
{
   return 0;
}

#endif /* FREEDRENO_COMPAT_SYS_MMAN_H */
