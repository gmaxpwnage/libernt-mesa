/*
 * Copyright 2026 LiberNT
 * SPDX-License-Identifier: MIT
 *
 * Only the thread id is asked for, to label debug messages.
 */

#ifndef FREEDRENO_COMPAT_SYS_SYSCALL_H
#define FREEDRENO_COMPAT_SYS_SYSCALL_H

#include "util/u_thread.h"

#define SYS_gettid 0
#define syscall(number) fd_libernt_thread_id()

#ifdef __cplusplus
extern "C"
#endif
int fd_libernt_thread_id(void);

#endif /* FREEDRENO_COMPAT_SYS_SYSCALL_H */
