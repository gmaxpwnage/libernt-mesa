/*
 * PROJECT:     LiberNT Direct3D user-mode driver for Qualcomm Adreno
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Gallium D3D10/11 target that renders with Freedreno into D3DKMT allocations
 * COPYRIGHT:   Copyright 2026 LiberNT Team
 */

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include <windows.h>
#include "winddk_compat.h"
#include <d3dkmthk.h>

#include "pipe/p_context.h"
#include "pipe/p_defines.h"
#include "pipe/p_screen.h"
#include "util/format/u_format.h"
#include "util/simple_mtx.h"
#include "util/u_inlines.h"
#include "util/u_math.h"
#include "util/u_memory.h"
#include "freedreno/libernt/freedreno_libernt_public.h"

#include "Resource.h"
#include <drivers/directx/softgpu_2d_shared.h>

/* The adapter's own driver is a software one or only shows pictures, so its
 * allocations are memory of this process that the GPU renders into.
 */
struct adreno_surface
{
   struct pipe_resource *resource;
   D3DKMT_HANDLE allocation;
   HANDLE owner;  /* The runtime's resource, NULL if it was opened */
   struct adreno_surface *next;
};

struct adreno_device
{
   void (*destroy_screen)(struct pipe_screen *screen);
   HANDLE runtime_device;
   HANDLE context;
   D3DDDI_DEVICECALLBACKS callbacks;
   D3DKMT_HANDLE paging_queue;
   D3DKMT_HANDLE paging_fence;
   simple_mtx_t lock;
   struct adreno_surface *surfaces;
};

HRESULT APIENTRY
OpenAdapter10(D3D10DDIARG_OPENADAPTER *open);

HRESULT APIENTRY
OpenAdapter10_2(D3D10DDIARG_OPENADAPTER *open);

HRESULT APIENTRY
adreno_open_adapter10(D3D10DDIARG_OPENADAPTER *open);

HRESULT APIENTRY
adreno_open_adapter10_2(D3D10DDIARG_OPENADAPTER *open);

struct pipe_screen *
d3d10_create_screen(void *adapter, void *runtime_device, const void *callbacks);

UINT
d3d10_get_pipeline_support_caps(void);

struct pipe_resource *
d3d10_create_resource(struct pipe_screen *screen,
                      const struct pipe_resource *templ,
                      const D3D10GalliumResourceDesc *desc,
                      void *runtime_resource, D3DKMT_HANDLE *allocation);

bool
d3d10_get_open_resource_desc(const D3D10DDIARG_OPENRESOURCE *open_resource,
                             D3D10GalliumResourceDesc *desc);

struct pipe_resource *
d3d10_open_resource(struct pipe_screen *screen,
                    const struct pipe_resource *templ,
                    const D3D10DDIARG_OPENRESOURCE *open_resource,
                    void *runtime_resource, D3DKMT_HANDLE *allocation);

void *
d3d10_get_present_context(struct pipe_screen *screen);

void
d3d10_finish_present(struct pipe_context *pipe);

bool
d3d10_rotate_resource_identities(struct pipe_context *pipe,
                                 struct pipe_resource *const *resources,
                                 void *const *runtime_resources,
                                 unsigned count);

void
d3d10_destroy_resource(struct pipe_context *pipe,
                       struct pipe_resource *resource);

/* The software driver uses the same allocations. */
static HRESULT
adreno_open_software_adapter(D3D10DDIARG_OPENADAPTER *open, const char *entry)
{
   HMODULE module = LoadLibraryW(L"softgpud3d.dll");
   PFND3D10DDI_OPENADAPTER open_adapter =
      module ? (PFND3D10DDI_OPENADAPTER)GetProcAddress(module, entry) : NULL;

   return open_adapter ? open_adapter(open) : E_FAIL;
}

HRESULT APIENTRY
adreno_open_adapter10(D3D10DDIARG_OPENADAPTER *open)
{
   return freedreno_libernt_open() ? OpenAdapter10(open) :
      adreno_open_software_adapter(open, "OpenAdapter10");
}

HRESULT APIENTRY
adreno_open_adapter10_2(D3D10DDIARG_OPENADAPTER *open)
{
   return freedreno_libernt_open() ? OpenAdapter10_2(open) :
      adreno_open_software_adapter(open, "OpenAdapter10_2");
}

static bool
adreno_create_context(struct adreno_device *device)
{
   D3DDDICB_CREATECONTEXT context = { 0 };
   D3DDDICB_CREATEPAGINGQUEUE queue = { 0 };

   if (FAILED(device->callbacks.pfnCreatePagingQueueCb(device->runtime_device, &queue)))
      return false;
   device->paging_queue = queue.hPagingQueue;
   device->paging_fence = queue.hSyncObject;
   if (FAILED(device->callbacks.pfnCreateContextCb(device->runtime_device, &context))) {
      D3DDDI_DESTROYPAGINGQUEUE destroy = { .hPagingQueue = device->paging_queue };

      device->callbacks.pfnDestroyPagingQueueCb(device->runtime_device, &destroy);
      return false;
   }
   device->context = context.hContext;
   return true;
}

static void
adreno_destroy_context(struct adreno_device *device)
{
   D3DDDICB_DESTROYCONTEXT context = { .hContext = device->context };
   D3DDDI_DESTROYPAGINGQUEUE queue = { .hPagingQueue = device->paging_queue };

   device->callbacks.pfnDestroyContextCb(device->runtime_device, &context);
   device->callbacks.pfnDestroyPagingQueueCb(device->runtime_device, &queue);
}

static void
adreno_destroy_screen(struct pipe_screen *screen)
{
   struct adreno_device *device = screen->winsys_priv;

   assert(!device->surfaces);
   device->destroy_screen(screen);
   adreno_destroy_context(device);
   simple_mtx_destroy(&device->lock);
   FREE(device);
}

struct pipe_screen *
d3d10_create_screen(void *adapter, void *runtime_device, const void *callbacks)
{
   struct adreno_device *device = CALLOC_STRUCT(adreno_device);
   struct pipe_screen *screen;

   (void)adapter;
   if (!device)
      return NULL;
   device->runtime_device = runtime_device;
   device->callbacks = *(const D3DDDI_DEVICECALLBACKS *)callbacks;
   if (!adreno_create_context(device)) {
      FREE(device);
      return NULL;
   }

   screen = freedreno_libernt_screen_create();
   if (!screen) {
      adreno_destroy_context(device);
      FREE(device);
      return NULL;
   }
   simple_mtx_init(&device->lock, mtx_plain);
   device->destroy_screen = screen->destroy;
   screen->destroy = adreno_destroy_screen;
   screen->winsys_priv = device;
   ((struct pipe_caps *)&screen->caps)->unordered_submission = true;
   return screen;
}

UINT
d3d10_get_pipeline_support_caps(void)
{
   return D3D11DDI_ENCODE_3DPIPELINESUPPORT_CAP(D3D11DDI_3DPIPELINELEVEL_10_0) |
          D3D11DDI_ENCODE_3DPIPELINESUPPORT_CAP(D3D11DDI_3DPIPELINELEVEL_10_1) |
          D3D11DDI_ENCODE_3DPIPELINESUPPORT_CAP(D3D11DDI_3DPIPELINELEVEL_11_0);
}

void *
d3d10_get_present_context(struct pipe_screen *screen)
{
   struct adreno_device *device = screen->winsys_priv;

   return device->context;
}

/* The kernel does not know which allocations the GPU still works on. */
void
d3d10_finish_present(struct pipe_context *pipe)
{
   struct pipe_screen *screen = pipe->screen;
   struct pipe_fence_handle *fence = NULL;

   pipe->flush(pipe, &fence, PIPE_FLUSH_END_OF_FRAME);
   if (fence) {
      screen->fence_finish(screen, NULL, fence, OS_TIMEOUT_INFINITE);
      screen->fence_reference(screen, &fence, NULL);
   }
}

static void
adreno_deallocate(struct adreno_device *device, HANDLE runtime_resource)
{
   D3DDDICB_DEALLOCATE deallocate = { .hResource = runtime_resource };

   device->callbacks.pfnDeallocateCb(device->runtime_device, &deallocate);
}

static void
adreno_unlock(struct adreno_device *device, D3DKMT_HANDLE allocation)
{
   D3DDDICB_UNLOCK unlock = { .NumAllocations = 1, .phAllocations = &allocation };

   device->callbacks.pfnUnlockCb(device->runtime_device, &unlock);
}

/* The display only shows what has a place in its own memory. */
static bool
adreno_make_resident(struct adreno_device *device, D3DKMT_HANDLE allocation)
{
   D3DDDI_MAKERESIDENT resident = {
      .hPagingQueue = device->paging_queue,
      .NumAllocations = 1,
      .AllocationList = &allocation,
      .Flags.CantTrimFurther = 1,
   };
   HRESULT hr = device->callbacks.pfnMakeResidentCb(device->runtime_device, &resident);

   if (hr == E_PENDING) {
      D3DDDICB_WAITFORSYNCHRONIZATIONOBJECTFROMCPU wait = {
         .ObjectCount = 1,
         .ObjectHandleArray = &device->paging_fence,
         .FenceValueArray = &resident.PagingFenceValue,
      };

      hr = device->callbacks.pfnWaitForSynchronizationObjectFromCpuCb(device->runtime_device, &wait);
   }
   return SUCCEEDED(hr);
}

/* The kernel and the software drivers read the first kind as well. */
struct adreno_layout {
   uint32_t size;
   uint32_t stride;                 /* 0: Freedreno's own layout */
   uint32_t second;                 /* offset of the second plane, or 0 */
   struct pipe_resource planes[2];
};

/* The lock keeps the allocation where it is until the surface goes. */
static struct pipe_resource *
adreno_import_allocation(struct adreno_device *device,
                         struct pipe_screen *screen,
                         const struct adreno_layout *layout,
                         D3DKMT_HANDLE allocation, HANDLE owner)
{
   struct adreno_surface *surface = CALLOC_STRUCT(adreno_surface);
   D3DDDICB_LOCK lock = { .hAllocation = allocation, .Flags.IgnoreSync = 1 };

   if (!surface)
      return NULL;
   if (FAILED(device->callbacks.pfnLockCb(device->runtime_device, &lock))) {
      FREE(surface);
      return NULL;
   }

   surface->resource =
      freedreno_libernt_import(screen, &layout->planes[0], lock.pData,
                               layout->second ? layout->second : layout->size,
                               layout->stride, NULL, NULL);
   if (surface->resource && layout->second) {
      struct pipe_resource *second =
         freedreno_libernt_import(screen, &layout->planes[1],
                                  (char *)lock.pData + layout->second,
                                  layout->size - layout->second, 0, NULL, NULL);

      if (!second)
         pipe_resource_reference(&surface->resource, NULL);
      else if (layout->planes[1].format == PIPE_FORMAT_S8_UINT)
         freedreno_libernt_attach_stencil(surface->resource, second);
      else
         surface->resource->next = second;
   }
   if (!surface->resource) {
      adreno_unlock(device, allocation);
      FREE(surface);
      return NULL;
   }
   surface->allocation = allocation;
   surface->owner = owner;

   simple_mtx_lock(&device->lock);
   surface->next = device->surfaces;
   device->surfaces = surface;
   simple_mtx_unlock(&device->lock);
   return surface->resource;
}

/* A single linear picture */
static bool
adreno_is_plain(const struct pipe_resource *templ, DXGI_FORMAT format)
{
   return templ->target == PIPE_TEXTURE_2D && !templ->last_level &&
          templ->nr_samples <= 1 && format != DXGI_FORMAT_NV12 &&
          !util_format_is_compressed(templ->format) &&
          !util_format_is_depth_or_stencil(templ->format);
}

static uint64_t
adreno_plane_size(struct pipe_screen *screen, struct pipe_resource *plane)
{
   struct pipe_resource *probe;
   uint64_t size = 0;

   plane->bind &= ~(PIPE_BIND_DISPLAY_TARGET | PIPE_BIND_SCANOUT | PIPE_BIND_SHARED);
   /* Freedreno moves a compressed resource to new memory for some uses. */
   if (plane->nr_samples > 1 || util_format_is_depth_or_stencil(plane->format))
      plane->bind |= PIPE_BIND_CONST_BW;
   else
      plane->bind |= PIPE_BIND_LINEAR;

   probe = screen->resource_create_unbacked(screen, plane, &size);
   pipe_resource_reference(&probe, NULL);
   return size;
}

static bool
adreno_get_layout(struct pipe_screen *screen, const struct pipe_resource *templ,
                  DXGI_FORMAT format, struct adreno_layout *layout)
{
   const bool stencil = templ->format == PIPE_FORMAT_Z32_FLOAT_S8X24_UINT;
   const unsigned block = util_format_get_blocksize(templ->format);
   uint64_t size;

   *layout = (struct adreno_layout) { .planes = { *templ } };
   if (adreno_is_plain(templ, format)) {
      /* The GPU writes linear images in blocks of 16x4 pixels, and formats of
       * three channels need the pitch of a tiled image. */
      layout->stride = align(util_format_get_stride(templ->format, templ->width0),
                             util_is_power_of_two_nonzero(block) ? MAX2(64, 16 * block) :
                                64 * util_next_power_of_two(block));
      size = (uint64_t)layout->stride * align(templ->height0, 4);
   } else {
      if (templ->target == PIPE_BUFFER)
         layout->planes[0].format = PIPE_FORMAT_R8_UNORM;
      else if (stencil)
         layout->planes[0].format = PIPE_FORMAT_Z32_FLOAT;
      size = adreno_plane_size(screen, &layout->planes[0]);
      if (size && (stencil || format == DXGI_FORMAT_NV12)) {
         struct pipe_resource *second = &layout->planes[1];
         uint64_t second_size;

         *second = *templ;
         if (stencil) {
            second->format = PIPE_FORMAT_S8_UINT;
         } else {
            second->format = PIPE_FORMAT_R8G8_UNORM;
            second->width0 /= 2;
            second->height0 /= 2;
         }
         second_size = adreno_plane_size(screen, second);
         if (!second_size || size > SOFTGPU_MAX_SWD3D_ALLOCATION_SIZE)
            return false;
         layout->second = align(size, 4096);
         size = layout->second + second_size;
      }
   }
   if (!size || size > SOFTGPU_MAX_SWD3D_ALLOCATION_SIZE)
      return false;
   layout->size = size;
   return true;
}

struct pipe_resource *
d3d10_create_resource(struct pipe_screen *screen,
                      const struct pipe_resource *templ,
                      const D3D10GalliumResourceDesc *desc,
                      void *runtime_resource, D3DKMT_HANDLE *allocation)
{
   struct adreno_device *device = screen->winsys_priv;
   D3DDDI_ALLOCATIONINFO info = { 0 };
   D3DDDICB_ALLOCATE allocate = {
      .hResource = runtime_resource,
      .NumAllocations = 1,
      .pAllocationInfo = &info,
   };
   SOFTGPU_ALLOCATION_PRIVATE_DATA primary;
   SOFTGPU_SWD3D_ALLOCATION_DATA shared;
   struct pipe_resource *resource;
   struct adreno_layout layout;

   *allocation = 0;
   if (!desc->Primary &&
       !(templ->bind & (PIPE_BIND_DISPLAY_TARGET | PIPE_BIND_SCANOUT | PIPE_BIND_SHARED))) {
      struct pipe_resource local = *templ;

      /* Freedreno's name for bytes */
      if (local.target == PIPE_BUFFER)
         local.format = PIPE_FORMAT_R8_UNORM;
      return screen->resource_create(screen, &local);
   }
   if (!adreno_get_layout(screen, templ, desc->Format, &layout) ||
       (desc->Primary && !layout.stride))
      return NULL;

   if (desc->Primary) {
      primary = (SOFTGPU_ALLOCATION_PRIVATE_DATA) {
         .Width = desc->Width,
         .Height = desc->Height,
         .BitsPerPixel = SOFTGPU_DISPLAY_BITS_PER_PIXEL,
         .Magic = SOFTGPU_ALLOCATION_PRIVATE_MAGIC,
         .Version = SOFTGPU_ALLOCATION_PRIVATE_VERSION,
         .Pitch = layout.stride,
         .Format = D3DDDIFMT_A8R8G8B8,
         .StorageHeight = desc->Height,
         .PlaneCount = 1,
         .PlanePitches = { layout.stride },
      };
      info.pPrivateDriverData = &primary;
      info.PrivateDriverDataSize = sizeof(primary);
      info.VidPnSourceId = desc->PrimaryVidPnSourceId;
      info.Flags.Primary = 1;
   } else {
      const bool linear = layout.stride || templ->target == PIPE_BUFFER;

      shared = (SOFTGPU_SWD3D_ALLOCATION_DATA) {
         .Width = desc->Width,
         .Height = MAX2(desc->Height, 1),
         .BitsPerPixel = util_format_get_blocksizebits(templ->format),
         .Magic = SOFTGPU_SWD3D_ALLOCATION_MAGIC,
         .Version = SOFTGPU_SWD3D_ALLOCATION_VERSION,
         .ByteSize = layout.size,
         .Stride = layout.stride ? layout.stride : layout.size,
         .ResourceDimension = desc->ResourceDimension |
                              (linear ? 0 : SOFTGPU_SWD3D_DIMENSION_PRIVATE),
         .Usage = desc->Usage,
         .BindFlags = desc->BindFlags,
         .MapFlags = desc->MapFlags,
         .MiscFlags = desc->MiscFlags,
         .Format = desc->Format,
         .SampleCount = desc->SampleDesc.Count,
         .SampleQuality = desc->SampleDesc.Quality,
         .MipLevels = desc->MipLevels,
         .ArraySize = desc->ArraySize,
         .Depth = MAX2(desc->Depth, 1),
      };
      info.pPrivateDriverData = &shared;
      info.PrivateDriverDataSize = sizeof(shared);
      info.VidPnSourceId = D3DDDI_ID_UNINITIALIZED;
   }
   if (FAILED(device->callbacks.pfnAllocateCb(device->runtime_device, &allocate)))
      return NULL;

   resource = !desc->Primary || adreno_make_resident(device, info.hAllocation) ?
      adreno_import_allocation(device, screen, &layout,
                               info.hAllocation, runtime_resource) : NULL;
   if (!resource) {
      adreno_deallocate(device, runtime_resource);
      return NULL;
   }
   *allocation = info.hAllocation;
   return resource;
}

static bool
adreno_read_allocation(const D3D10DDIARG_OPENRESOURCE *open_resource,
                       D3D10GalliumResourceDesc *desc,
                       uint32_t *size, uint32_t *stride, bool *own)
{
   const D3DDDI_OPENALLOCATIONINFO *info = open_resource->pOpenAllocationInfo;
   const SOFTGPU_SWD3D_ALLOCATION_DATA *shared = info->pPrivateDriverData;
   const SOFTGPU_ALLOCATION_PRIVATE_DATA *primary = info->pPrivateDriverData;

   if (open_resource->NumAllocations != 1)
      return false;

   if (info->PrivateDriverDataSize == sizeof(*shared) &&
       shared->Magic == SOFTGPU_SWD3D_ALLOCATION_MAGIC &&
       shared->Version == SOFTGPU_SWD3D_ALLOCATION_VERSION) {
      *desc = (D3D10GalliumResourceDesc) {
         .ResourceDimension =
            shared->ResourceDimension & ~SOFTGPU_SWD3D_DIMENSION_PRIVATE,
         .Usage = shared->Usage,
         .BindFlags = shared->BindFlags,
         .MapFlags = shared->MapFlags,
         .MiscFlags = shared->MiscFlags,
         .Format = shared->Format,
         .SampleDesc = { shared->SampleCount, shared->SampleQuality },
         .MipLevels = shared->MipLevels,
         .ArraySize = shared->ArraySize,
         .Width = shared->Width,
         .Height = shared->Height,
         .Depth = shared->Depth,
         .PrimaryVidPnSourceId = D3DDDI_ID_UNINITIALIZED,
      };
      *size = shared->ByteSize;
      *stride = shared->Stride;
      *own = shared->ResourceDimension & SOFTGPU_SWD3D_DIMENSION_PRIVATE;
      return true;
   }

   if (info->PrivateDriverDataSize >= SOFTGPU_ALLOCATION_PRIVATE_VERSION_1_SIZE &&
       primary->Magic == SOFTGPU_ALLOCATION_PRIVATE_MAGIC &&
       (primary->Format == D3DDDIFMT_A8R8G8B8 ||
        primary->Format == D3DDDIFMT_X8R8G8B8)) {
      *desc = (D3D10GalliumResourceDesc) {
         .ResourceDimension = D3D10DDIRESOURCE_TEXTURE2D,
         .Usage = D3D10_DDI_USAGE_DEFAULT,
         .BindFlags = D3D10_DDI_BIND_SHADER_RESOURCE | D3D10_DDI_BIND_RENDER_TARGET,
         .MiscFlags = D3D10_DDI_RESOURCE_MISC_SHARED,
         .Format = primary->Format == D3DDDIFMT_A8R8G8B8 ?
            DXGI_FORMAT_B8G8R8A8_UNORM : DXGI_FORMAT_B8G8R8X8_UNORM,
         .SampleDesc = { 1, 0 },
         .MipLevels = 1,
         .ArraySize = 1,
         .Width = primary->Width,
         .Height = primary->Height,
         .Depth = 1,
         .PrimaryVidPnSourceId = D3DDDI_ID_UNINITIALIZED,
      };
      *size = primary->Pitch * primary->Height;
      *stride = primary->Pitch;
      *own = false;
      return true;
   }

   return false;
}

bool
d3d10_get_open_resource_desc(const D3D10DDIARG_OPENRESOURCE *open_resource,
                             D3D10GalliumResourceDesc *desc)
{
   uint32_t size, stride;
   bool own;

   return adreno_read_allocation(open_resource, desc, &size, &stride, &own);
}

struct pipe_resource *
d3d10_open_resource(struct pipe_screen *screen,
                    const struct pipe_resource *templ,
                    const D3D10DDIARG_OPENRESOURCE *open_resource,
                    void *runtime_resource, D3DKMT_HANDLE *allocation)
{
   D3D10GalliumResourceDesc desc;
   struct adreno_layout layout;
   uint32_t size, stride;
   bool own;

   (void)runtime_resource;
   *allocation = 0;
   if (!adreno_read_allocation(open_resource, &desc, &size, &stride, &own) ||
       !adreno_get_layout(screen, templ, desc.Format, &layout))
      return NULL;
   if (layout.stride) {
      layout.stride = stride;
      layout.size = size;
   } else if (layout.size > size || (!own && templ->target != PIPE_BUFFER)) {
      return NULL;
   }

   *allocation = open_resource->pOpenAllocationInfo->hAllocation;
   return adreno_import_allocation(screen->winsys_priv, screen, &layout,
                                   *allocation, NULL);
}

static struct adreno_surface **
adreno_find_surface(struct adreno_device *device,
                    const struct pipe_resource *resource)
{
   struct adreno_surface **link = &device->surfaces;

   simple_mtx_assert_locked(&device->lock);
   while (*link && (*link)->resource != resource)
      link = &(*link)->next;
   return link;
}

bool
d3d10_rotate_resource_identities(struct pipe_context *pipe,
                                 struct pipe_resource *const *resources,
                                 void *const *runtime_resources,
                                 unsigned count)
{
   struct adreno_device *device = pipe->screen->winsys_priv;
   struct adreno_surface *surfaces[16];
   bool found = true;

   (void)runtime_resources;
   assert(count <= ARRAY_SIZE(surfaces));
   simple_mtx_lock(&device->lock);
   for (unsigned i = 0; i < count; i++) {
      surfaces[i] = *adreno_find_surface(device, resources[i]);
      found &= surfaces[i] != NULL;
   }
   simple_mtx_unlock(&device->lock);
   if (!found)
      return false;

   freedreno_libernt_rotate(pipe, resources, count);
   for (unsigned i = 0; i + 1 < count; i++)
      SWAP(surfaces[i]->allocation, surfaces[i + 1]->allocation);
   return true;
}

void
d3d10_destroy_resource(struct pipe_context *pipe,
                       struct pipe_resource *resource)
{
   struct adreno_device *device = pipe->screen->winsys_priv;
   struct adreno_surface **link, *surface;

   simple_mtx_lock(&device->lock);
   link = adreno_find_surface(device, resource);
   surface = *link;
   if (surface)
      *link = surface->next;
   simple_mtx_unlock(&device->lock);
   if (!surface)
      return;

   /* Another allocation may get the memory next. */
   d3d10_finish_present(pipe);
   adreno_unlock(device, surface->allocation);
   if (surface->owner)
      adreno_deallocate(device, surface->owner);
   FREE(surface);
}
