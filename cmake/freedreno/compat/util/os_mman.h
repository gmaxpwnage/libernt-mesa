/*
 * Copyright 2026 LiberNT
 * SPDX-License-Identifier: MIT
 */

#ifndef FREEDRENO_COMPAT_OS_MMAN_H
#define FREEDRENO_COMPAT_OS_MMAN_H

#include <sys/mman.h>

#define os_mmap mmap
#define os_munmap munmap

#endif /* FREEDRENO_COMPAT_OS_MMAN_H */
