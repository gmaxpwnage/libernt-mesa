/*
 * Copyright 2026 LiberNT
 * SPDX-License-Identifier: MIT
 *
 * The msm requests freedreno makes, carried out by the LiberNT Adreno driver.
 */

#include <windows.h>
#include <winioctl.h>
#include <stdbool.h>
#include <stdlib.h>
#include <xf86drm.h>

#include "drm-uapi/msm_drm.h"
#include "drivers/qcomadreno.h"
#include "freedreno_libernt_drm.h"
#include "freedreno_libernt_public.h"
#include "util/log.h"
#include "util/macros.h"
#include "util/os_time.h"
#include "util/simple_mtx.h"

#include "sys/syscall.h"

#define GPU_VA_START 0x80000000ull
#define GPU_VA_SIZE  0x80000000ull

struct libernt_bo {
   uint64_t gpu;
   uint64_t cpu;
   uint32_t size;
   uint32_t read_fence;
   uint32_t write_fence;
   bool used;
   bool shared;
   void (*release)(void *owner);
   void *owner;
};

static simple_mtx_t lock = SIMPLE_MTX_INITIALIZER;
static HANDLE device = INVALID_HANDLE_VALUE;
static struct libernt_bo *bos;
static uint32_t bo_capacity;
static QCOM_ADRENO_QUERY info;

static DWORD
request(DWORD code, void *in, DWORD in_size, void *out, DWORD out_size)
{
   OVERLAPPED overlapped = { 0 };
   DWORD returned, error = ERROR_SUCCESS;

   overlapped.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
   if (!overlapped.hEvent)
      return GetLastError();
   if (!DeviceIoControl(device, code, in, in_size, out, out_size, NULL, &overlapped))
      error = GetLastError();
   if (error == ERROR_SUCCESS || error == ERROR_IO_PENDING) {
      error = GetOverlappedResult(device, &overlapped, &returned, TRUE)
                 ? ERROR_SUCCESS : GetLastError();
   }
   CloseHandle(overlapped.hEvent);
   return error;
}

bool
freedreno_libernt_open(void)
{
   simple_mtx_lock(&lock);
   if (device == INVALID_HANDLE_VALUE) {
      device = CreateFileW(L"\\\\.\\QcomAdreno", GENERIC_READ | GENERIC_WRITE,
                           FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                           OPEN_EXISTING, FILE_FLAG_OVERLAPPED, NULL);
      if (device != INVALID_HANDLE_VALUE &&
          (request(IOCTL_QCOM_ADRENO_QUERY, NULL, 0, &info, sizeof(info)) ||
           info.State != QcomAdrenoReady)) {
         CloseHandle(device);
         device = INVALID_HANDLE_VALUE;
      }
   }
   bool opened = device != INVALID_HANDLE_VALUE;
   simple_mtx_unlock(&lock);
   return opened;
}

static struct libernt_bo *
find_bo(uint32_t handle)
{
   simple_mtx_assert_locked(&lock);
   if (!handle || handle > bo_capacity || !bos[handle - 1].used)
      return NULL;
   return &bos[handle - 1];
}

static uint32_t
new_bo(DWORD code, QCOM_ADRENO_BO bo)
{
   if (request(code, &bo, sizeof(bo), &bo, sizeof(bo)))
      return 0;

   simple_mtx_lock(&lock);
   if (bo.Handle > bo_capacity) {
      uint32_t capacity = MAX2(bo.Handle, MAX2(bo_capacity * 2, 256));
      struct libernt_bo *larger = realloc(bos, capacity * sizeof(*bos));
      if (!larger) {
         simple_mtx_unlock(&lock);
         request(IOCTL_QCOM_ADRENO_BO_CLOSE, &bo.Handle, sizeof(bo.Handle), NULL, 0);
         return 0;
      }
      memset(larger + bo_capacity, 0, (capacity - bo_capacity) * sizeof(*bos));
      bos = larger;
      bo_capacity = capacity;
   }
   bos[bo.Handle - 1] = (struct libernt_bo) {
      .gpu = bo.GpuAddress,
      .cpu = bo.CpuAddress,
      .size = bo.Size,
      .used = true,
      .shared = code == IOCTL_QCOM_ADRENO_BO_IMPORT,
   };
   simple_mtx_unlock(&lock);
   return bo.Handle;
}

static int
bo_create(struct drm_msm_gem_new *req)
{
   req->handle = new_bo(IOCTL_QCOM_ADRENO_BO_CREATE, (QCOM_ADRENO_BO) {
      .Size = req->size,
      .Flags = req->flags & MSM_BO_CACHED_COHERENT ? QCOM_ADRENO_BO_COHERENT : 0,
   });
   return req->handle ? 0 : -ENOMEM;
}

uint32_t
freedreno_libernt_import_memory(void *memory, uint32_t size, uint32_t padding)
{
   return new_bo(IOCTL_QCOM_ADRENO_BO_IMPORT, (QCOM_ADRENO_BO) {
      .Size = size,
      .CpuAddress = (uintptr_t)memory,
      .Flags = QCOM_ADRENO_BO_COHERENT,
      .Padding = padding,
   });
}

void
freedreno_libernt_set_owner(uint32_t handle, void (*release)(void *owner), void *owner)
{
   simple_mtx_lock(&lock);
   struct libernt_bo *bo = find_bo(handle);
   if (bo) {
      bo->release = release;
      bo->owner = owner;
   }
   simple_mtx_unlock(&lock);
}

static int
bo_close(uint32_t handle)
{
   struct libernt_bo closed = { 0 };

   /* The kernel may give the handle out again as soon as it is closed. */
   simple_mtx_lock(&lock);
   struct libernt_bo *bo = find_bo(handle);
   if (bo) {
      closed = *bo;
      bo->used = false;
   }
   simple_mtx_unlock(&lock);
   if (!bo)
      return -ENOENT;
   DWORD error = request(IOCTL_QCOM_ADRENO_BO_CLOSE, &handle, sizeof(handle), NULL, 0);
   if (closed.release)
      closed.release(closed.owner);
   return error ? -EIO : 0;
}

static int
bo_info(struct drm_msm_gem_info *req)
{
   int ret = 0;

   simple_mtx_lock(&lock);
   struct libernt_bo *bo = find_bo(req->handle);
   if (!bo)
      ret = -ENOENT;
   else if (req->info == MSM_INFO_GET_OFFSET)
      req->value = bo->cpu;
   else if (req->info == MSM_INFO_GET_IOVA)
      req->value = bo->gpu;
   else if (req->info != MSM_INFO_SET_NAME)
      ret = -EINVAL;
   simple_mtx_unlock(&lock);
   return ret;
}

static uint32_t
milliseconds_left(const struct drm_msm_timespec *timeout)
{
   int64_t left = timeout ? timeout->tv_sec * 1000000000ll + timeout->tv_nsec - os_time_get_nano() : 0;

   return left <= 0 ? 0 : MIN2(DIV_ROUND_UP(left, 1000000), INT32_MAX);
}

static int
wait_request(DWORD code, void *wait, DWORD size)
{
   switch (request(code, wait, size, NULL, 0)) {
   case ERROR_SUCCESS:
      return 0;
   case ERROR_SEM_TIMEOUT:
   case WAIT_TIMEOUT:
      return -ETIMEDOUT;
   default:
      return -EIO;
   }
}

static int
wait_fence(uint32_t fence, const struct drm_msm_timespec *timeout)
{
   QCOM_ADRENO_WAIT wait = { .Fence = fence, .Milliseconds = milliseconds_left(timeout) };

   return wait_request(IOCTL_QCOM_ADRENO_WAIT, &wait, sizeof(wait));
}

/* Other programs' work on the same memory. */
static int
wait_shared(uint32_t handle, const struct drm_msm_timespec *timeout)
{
   QCOM_ADRENO_BO_WAIT wait = { .Handle = handle, .Milliseconds = milliseconds_left(timeout) };

   return wait_request(IOCTL_QCOM_ADRENO_BO_WAIT, &wait, sizeof(wait));
}

static int
bo_cpu_prep(const struct drm_msm_gem_cpu_prep *req)
{
   const struct drm_msm_timespec *timeout = req->op & MSM_PREP_NOSYNC ? NULL : &req->timeout;
   uint32_t fences[2] = { 0 };
   bool shared = false;
   int ret = 0;

   simple_mtx_lock(&lock);
   struct libernt_bo *bo = find_bo(req->handle);
   if (bo) {
      fences[0] = bo->write_fence;
      if (req->op & MSM_PREP_WRITE)
         fences[1] = bo->read_fence;
      shared = bo->shared;
   }
   simple_mtx_unlock(&lock);
   if (!bo)
      return -ENOENT;

   for (unsigned i = 0; i < ARRAY_SIZE(fences) && !ret; i++) {
      if (fences[i])
         ret = wait_fence(fences[i], timeout);
   }
   if (shared && !ret)
      ret = wait_shared(req->handle, timeout);
   return !timeout && ret == -ETIMEDOUT ? -EBUSY : ret;
}

static int
submit(struct drm_msm_gem_submit *req)
{
   const struct drm_msm_gem_submit_bo *submit_bos = (void *)(uintptr_t)req->bos;
   const struct drm_msm_gem_submit_cmd *cmds = (void *)(uintptr_t)req->cmds;
   uint32_t fence = 0;
   int ret = 0;

   if (req->flags & (MSM_SUBMIT_FENCE_FD_IN | MSM_SUBMIT_FENCE_FD_OUT))
      return -EINVAL;

   const uint32_t limit = MAX2(MIN2(req->nr_cmds, QCOM_ADRENO_MAX_COMMANDS), 1);
   const size_t bytes = offsetof(QCOM_ADRENO_SUBMIT, Command) + limit * sizeof(QCOM_ADRENO_COMMAND);
   QCOM_ADRENO_SUBMIT *packet = calloc(1, bytes);
   if (!packet)
      return -ENOMEM;

   simple_mtx_lock(&lock);
   for (uint32_t i = 0; i < req->nr_bos; i++) {
      const struct libernt_bo *bo = find_bo(submit_bos[i].handle);
      if (!bo || !bo->shared)
         continue;
      if (packet->SharedCount < QCOM_ADRENO_MAX_SHARED)
         packet->Shared[packet->SharedCount] = submit_bos[i].handle;
      packet->SharedCount++;
   }
   simple_mtx_unlock(&lock);

   for (uint32_t next = 0; next < req->nr_cmds && !ret;) {
      packet->Count = 0;
      simple_mtx_lock(&lock);
      for (; next < req->nr_cmds && packet->Count < limit; next++) {
         const struct drm_msm_gem_submit_cmd *cmd = &cmds[next];
         const struct libernt_bo *bo =
            cmd->submit_idx < req->nr_bos ? find_bo(submit_bos[cmd->submit_idx].handle) : NULL;
         if (!bo || cmd->submit_offset > bo->size || cmd->size > bo->size - cmd->submit_offset) {
            ret = -EINVAL;
            break;
         }
         if (!cmd->size)
            continue;
         packet->Command[packet->Count++] = (QCOM_ADRENO_COMMAND) {
            .GpuAddress = bo->gpu + cmd->submit_offset,
            .Dwords = cmd->size / 4,
         };
      }
      simple_mtx_unlock(&lock);
      if (ret || !packet->Count)
         break;
      DWORD error = request(IOCTL_QCOM_ADRENO_SUBMIT, packet, bytes, packet,
                            offsetof(QCOM_ADRENO_SUBMIT, Command));
      if (error) {
         mesa_loge("qcomadreno refused a submission: %lu", error);
         ret = -EIO;
      } else {
         fence = packet->Fence;
      }
   }
   free(packet);

   if (fence) {
      simple_mtx_lock(&lock);
      for (uint32_t i = 0; i < req->nr_bos; i++) {
         struct libernt_bo *bo = find_bo(submit_bos[i].handle);
         if (!bo)
            continue;
         if (submit_bos[i].flags & MSM_SUBMIT_BO_WRITE)
            bo->write_fence = fence;
         else
            bo->read_fence = fence;
      }
      simple_mtx_unlock(&lock);
   }
   req->fence = fence;
   req->fence_fd = -1;
   return ret;
}

static int
get_param(struct drm_msm_param *req)
{
   QCOM_ADRENO_QUERY now;

   switch (req->param) {
   case MSM_PARAM_GPU_ID:
      req->value = (info.ChipId >> 24) * 100 + ((info.ChipId >> 16) & 0xff) * 10 +
                   ((info.ChipId >> 8) & 0xff);
      return 0;
   case MSM_PARAM_CHIP_ID:
      req->value = info.ChipId;
      return 0;
   case MSM_PARAM_GMEM_SIZE:
      req->value = info.GmemSize;
      return 0;
   case MSM_PARAM_GMEM_BASE:
      req->value = info.GmemBase;
      return 0;
   case MSM_PARAM_MAX_FREQ:
      req->value = info.Frequency;
      return 0;
   case MSM_PARAM_PRIORITIES:
      req->value = 1;
      return 0;
   case MSM_PARAM_VA_START:
      req->value = GPU_VA_START;
      return 0;
   case MSM_PARAM_VA_SIZE:
      req->value = GPU_VA_SIZE;
      return 0;
   case MSM_PARAM_TIMESTAMP:
   case MSM_PARAM_FAULTS:
      if (request(IOCTL_QCOM_ADRENO_QUERY, NULL, 0, &now, sizeof(now)))
         return -EIO;
      /* A restart costs only the client that caused it. */
      req->value = req->param == MSM_PARAM_FAULTS ? now.ClientRestarts : now.Timestamp;
      return 0;
   default:
      return -EINVAL;
   }
}

static int
queue_query(const struct drm_msm_submitqueue_query *req)
{
   QCOM_ADRENO_QUERY now;

   if (req->param != MSM_SUBMITQUEUE_PARAM_FAULTS || req->len < sizeof(uint64_t))
      return -EINVAL;
   if (request(IOCTL_QCOM_ADRENO_QUERY, NULL, 0, &now, sizeof(now)))
      return -EIO;
   *(uint64_t *)(uintptr_t)req->data = now.ClientRestarts;
   return 0;
}

int
drmCommandWriteRead(int fd, unsigned long command, void *data, unsigned long size)
{
   int ret;

   switch (command) {
   case DRM_MSM_GET_PARAM:
      ret = get_param(data);
      break;
   case DRM_MSM_GEM_NEW:
      ret = bo_create(data);
      break;
   case DRM_MSM_GEM_INFO:
      ret = bo_info(data);
      break;
   case DRM_MSM_GEM_CPU_PREP:
      ret = bo_cpu_prep(data);
      break;
   case DRM_MSM_GEM_SUBMIT:
      ret = submit(data);
      break;
   case DRM_MSM_WAIT_FENCE: {
      const struct drm_msm_wait_fence *req = data;
      ret = wait_fence(req->fence, &req->timeout);
      break;
   }
   case DRM_MSM_GEM_MADVISE:
      ((struct drm_msm_gem_madvise *)data)->retained = 1;
      ret = 0;
      break;
   case DRM_MSM_SUBMITQUEUE_NEW:
      ((struct drm_msm_submitqueue *)data)->id = 1;
      ret = 0;
      break;
   case DRM_MSM_SUBMITQUEUE_CLOSE:
      ret = 0;
      break;
   case DRM_MSM_SUBMITQUEUE_QUERY:
      ret = queue_query(data);
      break;
   default:
      ret = -EINVAL;
      break;
   }
   if (ret)
      errno = -ret;
   return ret;
}

int
drmIoctl(int fd, unsigned long code, void *arg)
{
   int ret = code == DRM_IOCTL_GEM_CLOSE ? bo_close(((struct drm_gem_close *)arg)->handle) : -EINVAL;

   if (!ret)
      return 0;
   errno = -ret;
   return -1;
}

drmVersionPtr
drmGetVersion(int fd)
{
   /* The minor version tells which of the requests above can be used. */
   static drmVersion version = { .version_major = 1, .version_minor = 9, .name = "msm" };
   return &version;
}
