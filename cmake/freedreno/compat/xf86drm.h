/*
 * Copyright 2026 LiberNT
 * SPDX-License-Identifier: MIT
 *
 * libdrm entry points freedreno uses, routed to the LiberNT Adreno driver.
 */

#ifndef FREEDRENO_COMPAT_XF86DRM_H
#define FREEDRENO_COMPAT_XF86DRM_H

#include <errno.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

#include "drm-uapi/drm.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DRM_NODE_RENDER 2

/* The V3D winsys has functions of the same names in the same library. */
#define drmGetVersion       fd_libernt_get_version
#define drmIoctl            fd_libernt_ioctl
#define drmCommandWriteRead fd_libernt_command

typedef struct _drmVersion {
   int version_major;
   int version_minor;
   int version_patchlevel;
   const char *name;
} drmVersion, *drmVersionPtr;

drmVersionPtr drmGetVersion(int fd);
int drmIoctl(int fd, unsigned long request, void *arg);
int drmCommandWriteRead(int fd, unsigned long command, void *data, unsigned long size);

static inline int
drmCommandWrite(int fd, unsigned long command, void *data, unsigned long size)
{
   return drmCommandWriteRead(fd, command, data, size);
}

static inline void
drmFreeVersion(drmVersionPtr version)
{
}

static inline int
drmGetCap(int fd, uint64_t capability, uint64_t *value)
{
   return -EINVAL;
}

static inline int
drmOpenWithType(const char *name, const char *busid, int type)
{
   return -1;
}

static inline int
drmPrimeFDToHandle(int fd, int prime_fd, uint32_t *handle)
{
   return -ENOSYS;
}

static inline int
drmPrimeHandleToFD(int fd, uint32_t handle, uint32_t flags, int *prime_fd)
{
   return -ENOSYS;
}

static inline int
drmSyncobjCreate(int fd, uint32_t flags, uint32_t *handle)
{
   return -ENOSYS;
}

static inline int
drmSyncobjDestroy(int fd, uint32_t handle)
{
   return -ENOSYS;
}

static inline int
drmSyncobjReset(int fd, const uint32_t *handles, uint32_t count)
{
   return -ENOSYS;
}

static inline int
drmSyncobjSignal(int fd, const uint32_t *handles, uint32_t count)
{
   return -ENOSYS;
}

static inline int
drmSyncobjFDToHandle(int fd, int obj_fd, uint32_t *handle)
{
   return -ENOSYS;
}

static inline int
drmSyncobjImportSyncFile(int fd, uint32_t handle, int sync_file_fd)
{
   return -ENOSYS;
}

static inline int
drmSyncobjExportSyncFile(int fd, uint32_t handle, int *sync_file_fd)
{
   return -ENOSYS;
}

#ifdef __cplusplus
}
#endif

#endif /* FREEDRENO_COMPAT_XF86DRM_H */
