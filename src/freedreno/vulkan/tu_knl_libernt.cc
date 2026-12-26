/*
 * Copyright 2026 LiberNT
 * SPDX-License-Identifier: MIT
 *
 * Runs the driver over the render node of the LiberNT Adreno driver.
 */

#include "tu_knl.h"

#include <windows.h>
#include <winioctl.h>
#include <d3dkmthk.h>

#include "drivers/qcomadreno.h"

#include "util/os_time.h"
#include "util/timespec.h"
#include "util/u_debug.h"

#include "tu_cs.h"
#include "tu_device.h"
#include "tu_dynamic_rendering.h"
#include "tu_queue.h"
#include "tu_rmv.h"

/* The ACPI vendor ID "QCOM" */
#define VENDOR_ID_QUALCOMM 0x4d4f4351

static DWORD
libernt_request(int fd, DWORD code, void *in, DWORD in_size, void *out, DWORD out_size)
{
   HANDLE device = LongToHandle(fd);
   OVERLAPPED overlapped = {};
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

static bool
libernt_query(int fd, QCOM_ADRENO_QUERY *info)
{
   return libernt_request(fd, IOCTL_QCOM_ADRENO_QUERY, NULL, 0, info, sizeof(*info)) == ERROR_SUCCESS;
}

static VkResult
libernt_wait_fence(int fd, uint32_t fence, uint64_t abs_timeout_ns)
{
   for (;;) {
      uint64_t now = os_time_get_nano();
      uint64_t left = abs_timeout_ns > now ? abs_timeout_ns - now : 0;
      QCOM_ADRENO_WAIT wait = {
         .Fence = fence,
         .Milliseconds = (ULONG) MIN2(left / 1000000 + (left % 1000000 != 0), INT32_MAX),
      };

      switch (libernt_request(fd, IOCTL_QCOM_ADRENO_WAIT, &wait, sizeof(wait), NULL, 0)) {
      case ERROR_SUCCESS:
         return VK_SUCCESS;
      case ERROR_SEM_TIMEOUT:
      case WAIT_TIMEOUT:
         if (os_time_get_nano() >= abs_timeout_ns)
            return VK_TIMEOUT;
         break;
      default:
         return VK_ERROR_DEVICE_LOST;
      }
   }
}

/* The GPU runs the submissions of all queues in order, so a fence number says it all. */
enum libernt_sync_state {
   LIBERNT_SYNC_UNSIGNALED,
   LIBERNT_SYNC_SIGNALED,
   LIBERNT_SYNC_FENCE,
};

struct libernt_sync {
   struct vk_sync vk;
   enum libernt_sync_state state;
   uint32_t fence;
};

static struct libernt_sync *
to_libernt_sync(struct vk_sync *sync)
{
   return container_of(sync, struct libernt_sync, vk);
}

static VkResult
libernt_sync_init(struct vk_device *device, struct vk_sync *_sync, uint64_t initial_value)
{
   struct libernt_sync *sync = to_libernt_sync(_sync);
   sync->state = initial_value ? LIBERNT_SYNC_SIGNALED : LIBERNT_SYNC_UNSIGNALED;
   sync->fence = 0;
   return VK_SUCCESS;
}

static void
libernt_sync_finish(struct vk_device *device, struct vk_sync *sync)
{
}

static VkResult
libernt_sync_reset(struct vk_device *device, struct vk_sync *sync)
{
   return libernt_sync_init(device, sync, 0);
}

static VkResult
libernt_sync_move(struct vk_device *device, struct vk_sync *_dst, struct vk_sync *_src)
{
   struct libernt_sync *dst = to_libernt_sync(_dst), *src = to_libernt_sync(_src);
   dst->state = src->state;
   dst->fence = src->fence;
   return libernt_sync_reset(device, _src);
}

static void
libernt_wait_for_submit(struct tu_device *device, uint64_t abs_timeout_ns)
{
   if (abs_timeout_ns >= INT64_MAX) {
      pthread_cond_wait(&device->timeline_cond, &device->submit_mutex);
      return;
   }

   struct timespec abstime;
   timespec_from_nsec(&abstime, abs_timeout_ns);
   pthread_cond_timedwait(&device->timeline_cond, &device->submit_mutex, &abstime);
}

static VkResult
libernt_sync_wait_many(struct vk_device *vk_device,
                       uint32_t wait_count,
                       const struct vk_sync_wait *waits,
                       enum vk_sync_wait_flags wait_flags,
                       uint64_t abs_timeout_ns)
{
   struct tu_device *device = container_of(vk_device, struct tu_device, vk);
   const bool any = wait_flags & VK_SYNC_WAIT_ANY;
   uint32_t fence;

   /* The kernel knows nothing of work the GPU was not given yet. */
   pthread_mutex_lock(&device->submit_mutex);
   for (;;) {
      bool signaled = false, unsignaled = false;

      fence = 0;
      for (uint32_t i = 0; i < wait_count; i++) {
         const struct libernt_sync *sync = to_libernt_sync(waits[i].sync);
         if (sync->state == LIBERNT_SYNC_SIGNALED)
            signaled = true;
         else if (sync->state == LIBERNT_SYNC_UNSIGNALED)
            unsignaled = true;
         else if (!fence || ((int32_t) (sync->fence - fence) < 0) == any)
            fence = sync->fence;
      }
      if (any && signaled)
         fence = 0;
      if (any && (signaled || fence) || !unsignaled)
         break;
      if ((uint64_t) os_time_get_nano() >= abs_timeout_ns) {
         pthread_mutex_unlock(&device->submit_mutex);
         return VK_TIMEOUT;
      }
      libernt_wait_for_submit(device, abs_timeout_ns);
   }
   pthread_mutex_unlock(&device->submit_mutex);

   if ((wait_flags & VK_SYNC_WAIT_PENDING) || !fence)
      return VK_SUCCESS;
   return libernt_wait_fence(device->fd, fence, abs_timeout_ns);
}

static const struct vk_sync_type libernt_sync_type = {
   .size = sizeof(struct libernt_sync),
   .features = (enum vk_sync_features)
               (VK_SYNC_FEATURE_BINARY |
                VK_SYNC_FEATURE_GPU_WAIT |
                VK_SYNC_FEATURE_GPU_MULTI_WAIT |
                VK_SYNC_FEATURE_CPU_WAIT |
                VK_SYNC_FEATURE_CPU_RESET |
                VK_SYNC_FEATURE_WAIT_ANY |
                VK_SYNC_FEATURE_WAIT_PENDING),
   .init = libernt_sync_init,
   .finish = libernt_sync_finish,
   .reset = libernt_sync_reset,
   .move = libernt_sync_move,
   .wait_many = libernt_sync_wait_many,
};

static VkResult
libernt_device_init(struct tu_device *dev)
{
   QCOM_ADRENO_QUERY info;

   dev->fd = dev->physical_device->local_fd;
   if (!libernt_query(dev->fd, &info))
      return vk_error(dev, VK_ERROR_INITIALIZATION_FAILED);
   dev->fault_count = info.ClientRestarts;
   return VK_SUCCESS;
}

static void
libernt_device_finish(struct tu_device *dev)
{
}

static int
libernt_device_get_gpu_timestamp(struct tu_device *dev, uint64_t *ts)
{
   QCOM_ADRENO_QUERY info;

   if (!libernt_query(dev->fd, &info))
      return -EIO;
   *ts = info.Timestamp;
   return 0;
}

static int
libernt_device_get_suspend_count(struct tu_device *dev, uint64_t *suspend_count)
{
   *suspend_count = 0;
   return 0;
}

static VkResult
libernt_device_check_status(struct tu_device *dev)
{
   QCOM_ADRENO_QUERY info;

   if (!libernt_query(dev->fd, &info))
      return vk_device_set_lost(&dev->vk, "qcomadreno does not answer");
   if (info.ClientRestarts != dev->fault_count)
      return vk_device_set_lost(&dev->vk, "GPU hung");
   return VK_SUCCESS;
}

static int
libernt_submitqueue_new(struct tu_device *dev, struct tu_queue *queue)
{
   queue->msm_queue_id = 1;
   return 0;
}

static void
libernt_submitqueue_close(struct tu_device *dev, struct tu_queue *queue)
{
}

static VkResult
libernt_bo_new(struct tu_device *dev, struct vk_object_base *base, struct tu_bo **out_bo,
               DWORD code, QCOM_ADRENO_BO request, const char *name)
{
   DWORD error = libernt_request(dev->fd, code, &request, sizeof(request), &request, sizeof(request));
   if (error) {
      return vk_errorf(dev, VK_ERROR_OUT_OF_DEVICE_MEMORY, "no buffer of %llu bytes: %lu",
                       (unsigned long long) request.Size, error);
   }

   struct tu_bo *bo = tu_device_lookup_bo(dev, request.Handle);
   assert(bo && !bo->gem_handle);
   *bo = (struct tu_bo) {
      .gem_handle = request.Handle,
      .size = request.Size,
      .iova = request.GpuAddress,
      .map = (void *)(uintptr_t) request.CpuAddress,
      .name = tu_debug_bos_add(dev, request.Size, name),
      .refcnt = 1,
      .never_unmap = true,
      .base = base,
   };
   *out_bo = bo;

   TU_RMV(bo_allocate, dev, bo);
   return VK_SUCCESS;
}

static VkResult
libernt_bo_init(struct tu_device *dev, struct vk_object_base *base,
                struct tu_bo **out_bo, uint64_t size, uint64_t client_iova,
                VkMemoryPropertyFlags mem_property, enum tu_bo_alloc_flags flags,
                struct tu_sparse_vma *lazy_vma, const char *name)
{
   assert(!client_iova && !lazy_vma);
   return libernt_bo_new(dev, base, out_bo, IOCTL_QCOM_ADRENO_BO_CREATE, (QCOM_ADRENO_BO) {
      .Size = size,
      .Flags = mem_property & VK_MEMORY_PROPERTY_HOST_CACHED_BIT ? (ULONG) QCOM_ADRENO_BO_COHERENT : 0,
   }, name);
}

static VkResult
libernt_bo_init_host(struct tu_device *dev, struct vk_object_base *base,
                     struct tu_bo **out_bo, uint64_t size, void *memory)
{
   return libernt_bo_new(dev, base, out_bo, IOCTL_QCOM_ADRENO_BO_IMPORT, (QCOM_ADRENO_BO) {
      .Size = size,
      .CpuAddress = (uintptr_t) memory,
      .Flags = QCOM_ADRENO_BO_COHERENT,
   }, "host memory");
}

static VkResult
libernt_bo_init_dmabuf(struct tu_device *dev, struct tu_bo **out_bo, uint64_t size,
                       enum tu_bo_alloc_flags flags, int prime_fd)
{
   return vk_error(dev, VK_ERROR_INVALID_EXTERNAL_HANDLE);
}

static int
libernt_bo_export_dmabuf(struct tu_device *dev, struct tu_bo *bo)
{
   return -1;
}

static VkResult
libernt_bo_map(struct tu_device *dev, struct tu_bo *bo, void *placed_addr)
{
   return vk_error(dev, VK_ERROR_MEMORY_MAP_FAILED);
}

static void
libernt_bo_allow_dump(struct tu_device *dev, struct tu_bo *bo)
{
}

static void
libernt_bo_finish(struct tu_device *dev, struct tu_bo *bo)
{
   if (!p_atomic_dec_zero(&bo->refcnt))
      return;

   uint32_t handle = bo->gem_handle;

   TU_RMV(bo_destroy, dev, bo);
   tu_debug_bos_del(dev, bo);

   /* The kernel may give the handle out again as soon as it is closed. */
   memset(bo, 0, sizeof(*bo));
   libernt_request(dev->fd, IOCTL_QCOM_ADRENO_BO_CLOSE, &handle, sizeof(handle), NULL, 0);
}

static void *
libernt_submit_create(struct tu_device *device)
{
   return vk_zalloc(&device->vk.alloc, sizeof(struct util_dynarray), 8,
                    VK_SYSTEM_ALLOCATION_SCOPE_DEVICE);
}

static void
libernt_submit_finish(struct tu_device *device, void *submit)
{
   util_dynarray_fini((struct util_dynarray *) submit);
   vk_free(&device->vk.alloc, submit);
}

static void
libernt_submit_add_entries(struct tu_device *device, void *submit,
                           struct tu_cs_entry *entries, unsigned num_entries)
{
   for (unsigned i = 0; i < num_entries; i++) {
      if (!entries[i].size)
         continue;
      QCOM_ADRENO_COMMAND command = {
         .GpuAddress = entries[i].bo->iova + entries[i].offset,
         .Dwords = entries[i].size / 4,
      };
      util_dynarray_append((struct util_dynarray *) submit, command);
   }
}

static void
libernt_submit_add_bind(struct tu_device *device, void *submit,
                        struct tu_sparse_vma *vma, uint64_t vma_offset,
                        struct tu_bo *bo, uint64_t bo_offset, uint64_t size)
{
   UNREACHABLE("no sparse memory");
}

static VkResult
libernt_queue_submit(struct tu_queue *queue, void *submit,
                     struct vk_sync_wait *waits, uint32_t wait_count,
                     struct vk_sync_signal *signals, uint32_t signal_count,
                     struct tu_u_trace_submission_data *u_trace_submission_data)
{
   struct tu_device *device = queue->device;
   const struct util_dynarray *commands = (const struct util_dynarray *) submit;
   const uint32_t count = util_dynarray_num_elements(commands, QCOM_ADRENO_COMMAND);
   const QCOM_ADRENO_COMMAND *command = (const QCOM_ADRENO_COMMAND *) commands->data;
   uint32_t fence = queue->fence > 0 ? queue->fence : 0;

   if (count) {
      const uint32_t limit = MIN2(count, QCOM_ADRENO_MAX_COMMANDS);
      const size_t bytes = offsetof(QCOM_ADRENO_SUBMIT, Command) + limit * sizeof(*command);
      QCOM_ADRENO_SUBMIT *packet = (QCOM_ADRENO_SUBMIT *)
         vk_zalloc(&device->vk.alloc, bytes, 8, VK_SYSTEM_ALLOCATION_SCOPE_COMMAND);
      if (!packet)
         return vk_error(device, VK_ERROR_OUT_OF_HOST_MEMORY);

      DWORD error = ERROR_SUCCESS;
      for (uint32_t next = 0; next < count && !error; next += packet->Count) {
         packet->Count = MIN2(count - next, limit);
         memcpy(packet->Command, command + next, packet->Count * sizeof(*command));
         error = libernt_request(device->fd, IOCTL_QCOM_ADRENO_SUBMIT, packet, bytes,
                                 packet, offsetof(QCOM_ADRENO_SUBMIT, Command));
      }
      if (!error)
         fence = packet->Fence;
      vk_free(&device->vk.alloc, packet);
      if (error)
         return vk_device_set_lost(&device->vk, "submit failed: %lu", error);
      p_atomic_set(&queue->fence, fence);
   } else {
      for (uint32_t i = 0; i < wait_count; i++) {
         const struct libernt_sync *sync = to_libernt_sync(waits[i].sync);
         if (sync->state == LIBERNT_SYNC_FENCE &&
             (!fence || (int32_t) (sync->fence - fence) > 0))
            fence = sync->fence;
      }
   }

   for (uint32_t i = 0; i < signal_count; i++) {
      struct libernt_sync *sync = to_libernt_sync(signals[i].sync);
      sync->fence = fence;
      sync->state = fence ? LIBERNT_SYNC_FENCE : LIBERNT_SYNC_SIGNALED;
   }
   return VK_SUCCESS;
}

static VkResult
libernt_queue_wait_fence(struct tu_queue *queue, uint32_t fence, uint64_t timeout_ns)
{
   return libernt_wait_fence(queue->device->fd, fence, os_time_get_absolute_timeout(timeout_ns));
}

static VkResult
libernt_sparse_vma_init(struct tu_device *dev, struct vk_object_base *base,
                        struct tu_sparse_vma *out_vma, uint64_t *out_iova,
                        enum tu_sparse_vma_flags flags, uint64_t size, uint64_t client_iova)
{
   return vk_error(dev, VK_ERROR_FEATURE_NOT_PRESENT);
}

static void
libernt_sparse_vma_finish(struct tu_device *dev, struct tu_sparse_vma *vma)
{
}

static const struct tu_knl libernt_knl_funcs = {
   .name = "libernt",

   .device_init = libernt_device_init,
   .device_finish = libernt_device_finish,
   .device_get_gpu_timestamp = libernt_device_get_gpu_timestamp,
   .device_get_suspend_count = libernt_device_get_suspend_count,
   .device_check_status = libernt_device_check_status,
   .submitqueue_new = libernt_submitqueue_new,
   .submitqueue_close = libernt_submitqueue_close,
   .bo_init = libernt_bo_init,
   .bo_init_host = libernt_bo_init_host,
   .bo_init_dmabuf = libernt_bo_init_dmabuf,
   .bo_export_dmabuf = libernt_bo_export_dmabuf,
   .bo_map = libernt_bo_map,
   .bo_allow_dump = libernt_bo_allow_dump,
   .bo_finish = libernt_bo_finish,
   .submit_create = libernt_submit_create,
   .submit_finish = libernt_submit_finish,
   .submit_add_entries = libernt_submit_add_entries,
   .submit_add_bind = libernt_submit_add_bind,
   .queue_submit = libernt_queue_submit,
   .queue_wait_fence = libernt_queue_wait_fence,
   .sparse_vma_init = libernt_sparse_vma_init,
   .sparse_vma_finish = libernt_sparse_vma_finish,
};

/* The display processor's adapter, whose user mode drivers are for this GPU */
static uint64_t
libernt_find_adapter(void)
{
   D3DKMT_ENUMADAPTERS2 list = {};
   D3DKMT_ADAPTERINFO adapters[MAX_ENUM_ADAPTERS];
   uint64_t luid = 0;

   list.NumAdapters = ARRAY_SIZE(adapters);
   list.pAdapters = adapters;
   if (D3DKMTEnumAdapters2(&list) < 0)
      return 0;
   for (uint32_t i = 0; i < list.NumAdapters; i++) {
      D3DKMT_QUERY_DEVICE_IDS ids = {};
      D3DKMT_QUERYADAPTERINFO query = {};
      D3DKMT_CLOSEADAPTER close = { adapters[i].hAdapter };

      query.hAdapter = adapters[i].hAdapter;
      query.Type = KMTQAITYPE_PHYSICALADAPTERDEVICEIDS;
      query.pPrivateDriverData = &ids;
      query.PrivateDriverDataSize = sizeof(ids);
      if (!luid && D3DKMTQueryAdapterInfo(&query) >= 0 &&
          ids.DeviceIds.VendorID == VENDOR_ID_QUALCOMM) {
         STATIC_ASSERT(sizeof(luid) == sizeof(adapters[i].AdapterLuid));
         memcpy(&luid, &adapters[i].AdapterLuid, sizeof(luid));
      }
      D3DKMTCloseAdapter(&close);
   }
   return luid;
}

VkResult
tu_knl_libernt_load(struct tu_instance *instance)
{
   VkResult result = VK_ERROR_INCOMPATIBLE_DRIVER;
   struct tu_physical_device *device;
   QCOM_ADRENO_QUERY info;

   HANDLE handle = CreateFileW(L"\\\\.\\QcomAdreno", GENERIC_READ | GENERIC_WRITE,
                               FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                               OPEN_EXISTING, FILE_FLAG_OVERLAPPED, NULL);
   if (handle == INVALID_HANDLE_VALUE)
      return VK_ERROR_INCOMPATIBLE_DRIVER;

   /* The C library has no descriptors for this kind of device. */
   const int fd = HandleToLong(handle);
   if (!libernt_query(fd, &info) || info.State != QcomAdrenoReady)
      goto fail_close;

   device = (struct tu_physical_device *)
      vk_zalloc(&instance->vk.alloc, sizeof(*device), 8, VK_SYSTEM_ALLOCATION_SCOPE_INSTANCE);
   if (!device) {
      result = vk_error(instance, VK_ERROR_OUT_OF_HOST_MEMORY);
      goto fail_close;
   }

   device->instance = instance;
   device->local_fd = fd;
   device->master_fd = -1;
   device->kgsl_dma_fd = -1;

   device->dev_id.chip_id = info.ChipId;
   device->dev_id.gpu_id = (info.ChipId >> 24) * 100 + ((info.ChipId >> 16) & 0xff) * 10 +
                           ((info.ChipId >> 8) & 0xff);
   device->gmem_size = debug_get_num_option("TU_GMEM", info.GmemSize);
   device->gmem_base = info.GmemBase;

   device->has_cached_coherent_memory = true;
   device->submitqueue_priority_count = 1;
   device->is_perf_cntr_selectable = false;
   device->uche_trap_base = 0x1fffffffff000ull;
   device->adapter_luid = libernt_find_adapter();

   /* Every client has these addresses for itself. */
   device->va_start = 0x80000000;
   device->va_size = 0x80000000;

   device->ubwc_config.highest_bank_bit = 0;
   device->ubwc_config.bank_swizzle_levels = ~0;
   device->ubwc_config.macrotile_mode = FDL_MACROTILE_INVALID;

   device->timeline_type = vk_sync_timeline_get_type(&libernt_sync_type);
   device->sync_types[0] = &libernt_sync_type;
   device->sync_types[1] = &device->timeline_type.sync;
   device->sync_types[2] = NULL;

   device->heap.size = tu_get_system_heap_size(device);
   device->heap.used = 0u;
   device->heap.flags = VK_MEMORY_HEAP_DEVICE_LOCAL_BIT;

   instance->knl = &libernt_knl_funcs;

   result = tu_physical_device_init(device, instance);
   if (result != VK_SUCCESS)
      goto fail_free;

   list_addtail(&device->vk.link, &instance->vk.physical_devices.list);
   return VK_SUCCESS;

fail_free:
   vk_free(&instance->vk.alloc, device);
fail_close:
   tu_knl_libernt_close(fd);
   return result;
}

void
tu_knl_libernt_close(int fd)
{
   CloseHandle(LongToHandle(fd));
}
