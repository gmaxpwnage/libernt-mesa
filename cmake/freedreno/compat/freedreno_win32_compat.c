/*
 * Copyright 2026 LiberNT
 * SPDX-License-Identifier: MIT
 *
 * The threading calls freedreno makes, for the Windows build.
 */

#include <windows.h>
#include <pthread.h>

#include "util/macros.h"

#include "sys/syscall.h"

int
fd_libernt_thread_id(void)
{
   return GetCurrentThreadId();
}

int
pthread_mutex_lock(pthread_mutex_t *mutex)
{
   AcquireSRWLockExclusive((SRWLOCK *)mutex);
   return 0;
}

int
pthread_mutex_unlock(pthread_mutex_t *mutex)
{
   ReleaseSRWLockExclusive((SRWLOCK *)mutex);
   return 0;
}

int
pthread_cond_wait(pthread_cond_t *cond, pthread_mutex_t *mutex)
{
   return SleepConditionVariableSRW((CONDITION_VARIABLE *)cond, (SRWLOCK *)mutex, INFINITE, 0) ? 0 : EINVAL;
}

int
pthread_cond_broadcast(pthread_cond_t *cond)
{
   WakeAllConditionVariable((CONDITION_VARIABLE *)cond);
   return 0;
}

/* The time is on the monotonic clock. */
int
pthread_cond_timedwait(pthread_cond_t *cond, pthread_mutex_t *mutex, const struct timespec *abstime)
{
   const int64_t left = (int64_t)abstime->tv_sec * 1000000000 + abstime->tv_nsec - os_time_get_nano();
   const DWORD milliseconds = left > 0 ? (DWORD)MIN2(left / 1000000 + 1, INT32_MAX) : 0;

   if (SleepConditionVariableSRW((CONDITION_VARIABLE *)cond, (SRWLOCK *)mutex, milliseconds, 0))
      return 0;
   return GetLastError() == ERROR_TIMEOUT ? ETIMEDOUT : EINVAL;
}
