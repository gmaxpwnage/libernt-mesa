/*
 * Copyright 2026 LiberNT
 * SPDX-License-Identifier: MIT
 *
 * The pthread mutex and condition subset freedreno uses, over slim
 * reader/writer locks.
 */

#ifndef FREEDRENO_COMPAT_PTHREAD_H
#define FREEDRENO_COMPAT_PTHREAD_H

typedef struct { void *lock; } pthread_mutex_t;
typedef struct { void *variable; } pthread_cond_t;
typedef clockid_t pthread_condattr_t;

#define PTHREAD_MUTEX_INITIALIZER { 0 }
#define PTHREAD_COND_INITIALIZER { 0 }

#ifdef __cplusplus
extern "C" {
#endif

int pthread_mutex_lock(pthread_mutex_t *mutex);
int pthread_mutex_unlock(pthread_mutex_t *mutex);
int pthread_cond_wait(pthread_cond_t *cond, pthread_mutex_t *mutex);
int pthread_cond_timedwait(pthread_cond_t *cond, pthread_mutex_t *mutex, const struct timespec *abstime);
int pthread_cond_broadcast(pthread_cond_t *cond);

static inline int
pthread_mutex_init(pthread_mutex_t *mutex, const void *attributes)
{
   mutex->lock = NULL;
   return 0;
}

static inline int
pthread_mutex_destroy(pthread_mutex_t *mutex)
{
   return 0;
}

static inline int
pthread_condattr_init(pthread_condattr_t *attributes)
{
   *attributes = CLOCK_REALTIME;
   return 0;
}

static inline int
pthread_condattr_setclock(pthread_condattr_t *attributes, clockid_t clock)
{
   *attributes = clock;
   return clock == CLOCK_MONOTONIC ? 0 : EINVAL;
}

static inline int
pthread_condattr_destroy(pthread_condattr_t *attributes)
{
   return 0;
}

static inline int
pthread_cond_init(pthread_cond_t *cond, const pthread_condattr_t *attributes)
{
   cond->variable = NULL;
   return 0;
}

static inline int
pthread_cond_destroy(pthread_cond_t *cond)
{
   return 0;
}

#ifdef __cplusplus
}
#endif

#endif /* FREEDRENO_COMPAT_PTHREAD_H */
