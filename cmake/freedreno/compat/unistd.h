/*
 * Copyright 2026 LiberNT
 * SPDX-License-Identifier: MIT
 *
 * The descriptor calls freedreno makes.
 */

#ifndef FREEDRENO_COMPAT_UNISTD_H
#define FREEDRENO_COMPAT_UNISTD_H

#include <io.h>
#include <process.h>

#include "util/u_cpu_detect.h"

#define usleep(usec) os_time_sleep(usec)
#define _SC_NPROCESSORS_ONLN 0
#define sysconf(name) ((long)util_get_cpu_caps()->nr_cpus)

#endif /* FREEDRENO_COMPAT_UNISTD_H */
