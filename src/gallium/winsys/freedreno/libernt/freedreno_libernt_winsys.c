/*
 * Copyright 2026 LiberNT
 * SPDX-License-Identifier: MIT
 */

#include <windows.h>
#include <fcntl.h>
#include <io.h>

#include "drm-uapi/drm_fourcc.h"
#include "frontend/winsys_handle.h"
#include "pipe/p_context.h"
#include "pipe/p_state.h"
#include "util/box.h"
#include "util/driconf.h"
#include "util/macros.h"
#include "util/os_time.h"
#include "util/u_queue.h"
#include "util/u_math.h"
#include "util/u_inlines.h"
#include "freedreno/freedreno_resource.h"
#include "freedreno/freedreno_screen.h"
#include "freedreno_libernt_drm.h"
#include "freedreno_libernt_public.h"

static const driOptionDescription freedreno_libernt_driconf[] = {
#include "freedreno/driinfo_freedreno.h"
/* Direct3D shaders know the second blend source only as the second output. */
DRI_CONF_SECTION_MISCELLANEOUS
   DRI_CONF_DUAL_COLOR_BLEND_BY_LOCATION(true)
DRI_CONF_SECTION_END
};

struct pipe_screen *
freedreno_libernt_screen_create(void)
{
   if (!freedreno_libernt_open())
      return NULL;

   /* Freedreno duplicates and closes a C runtime descriptor, and the runtime
    * takes no handle to a device of this kind: this one stands in for it.
    */
   int fd = _open("NUL", _O_RDWR | _O_BINARY);
   if (fd < 0)
      return NULL;

   driOptionCache options_info = { 0 };
   driOptionCache options = { 0 };
   driParseOptionInfo(&options_info, freedreno_libernt_driconf,
                      ARRAY_SIZE(freedreno_libernt_driconf));
   const struct pipe_screen_config config = {
      .options = &options,
      .options_info = &options_info,
   };
   struct pipe_screen *screen = fd_screen_create(fd, &config, NULL);
   driDestroyOptionCache(&options);
   driDestroyOptionInfo(&options_info);
   _close(fd);
   return screen;
}

struct pipe_resource *
freedreno_libernt_import(struct pipe_screen *screen,
                         const struct pipe_resource *templ,
                         void *memory, uint32_t size, uint32_t stride,
                         void (*release)(void *owner), void *owner)
{
   /* The GPU accesses a linear image in blocks of four rows, and a surface of another driver may end earlier. */
   const uint32_t blocks = stride * align(templ->height0, 4);
   const uint32_t padding = blocks > size ? blocks - size : 0;
   uint32_t handle = freedreno_libernt_import_memory(memory, size, padding);
   if (!handle)
      return NULL;

   /* Freedreno asks the kernel for the size of a buffer it does not know. */
   struct fd_bo *bo = fd_bo_from_handle(fd_screen(screen)->dev, handle,
                                        align(size + padding, 4096));
   if (!bo)
      return NULL;

   struct winsys_handle whandle = {
      .type = WINSYS_HANDLE_TYPE_KMS,
      .handle = (HANDLE)(uintptr_t)handle,
      .stride = stride,
      .modifier = DRM_FORMAT_MOD_LINEAR,
   };
   struct pipe_resource *resource = NULL;
   if (stride) {
      resource = screen->resource_from_handle(screen, templ, &whandle, 0);
   } else {
      struct pipe_memory_object *object =
         screen->memobj_create_from_handle(screen, &whandle, false);

      if (object) {
         resource = screen->resource_from_memobj(screen, templ, object, 0);
         screen->memobj_destroy(screen, object);
      }
   }
   if (resource && release)
      freedreno_libernt_set_owner(handle, release, owner);
   fd_bo_del(bo);
   return resource;
}

bool
freedreno_libernt_import_images(struct pipe_screen *screen, void *memory,
                                uint32_t size,
                                const struct freedreno_libernt_image *images,
                                unsigned count,
                                struct pipe_resource **resources)
{
   const uint32_t handle = freedreno_libernt_import_memory(memory, size, 0);
   unsigned done = 0;

   if (!handle)
      return false;
   struct fd_bo *bo = fd_bo_from_handle(fd_screen(screen)->dev, handle, align(size, 4096));
   if (!bo)
      return false;
   for (; done < count; done++) {
      struct winsys_handle whandle = {
         .type = WINSYS_HANDLE_TYPE_KMS,
         .handle = (HANDLE)(uintptr_t)handle,
         .offset = images[done].offset,
         .stride = images[done].stride,
         .modifier = images[done].compressed ? DRM_FORMAT_MOD_QCOM_COMPRESSED :
                                               DRM_FORMAT_MOD_LINEAR,
      };

      resources[done] = screen->resource_from_handle(screen, &images[done].templ, &whandle, 0);
      if (!resources[done])
         break;
   }
   fd_bo_del(bo);
   if (done == count)
      return true;
   while (done)
      pipe_resource_reference(&resources[--done], NULL);
   return false;
}

void
freedreno_libernt_attach_stencil(struct pipe_resource *depth,
                                 struct pipe_resource *stencil)
{
   depth->format = PIPE_FORMAT_Z32_FLOAT_S8X24_UINT;
   fd_resource(depth)->stencil = fd_resource(stencil);
}

void
freedreno_libernt_rotate(struct pipe_context *context,
                         struct pipe_resource *const *resources, unsigned count)
{
   context->flush(context, NULL, 0);
   fd_resource_rotate_storage(context, resources, count);
}

void
freedreno_libernt_present(struct pipe_context *context,
                          struct pipe_resource *resource, HDC hdc)
{
   const unsigned width = resource->width0, height = resource->height0;
   struct pipe_transfer *transfer = NULL;
   struct pipe_box box;

   /* TODO: scan out or compose the buffer itself instead of copying it */
   u_box_2d(0, 0, width, height, &box);
   const void *map = context->texture_map(context, resource, 0, PIPE_MAP_READ,
                                          &box, &transfer);
   if (!map)
      return;

   BITMAPINFO bmi = { 0 };
   bmi.bmiHeader.biSize = sizeof(bmi.bmiHeader);
   bmi.bmiHeader.biWidth = transfer->stride / 4;
   bmi.bmiHeader.biHeight = -(LONG)height;
   bmi.bmiHeader.biPlanes = 1;
   bmi.bmiHeader.biBitCount = 32;
   bmi.bmiHeader.biCompression = BI_RGB;
   SetDIBitsToDevice(hdc, 0, 0, width, height, 0, 0, 0, height, map, &bmi,
                     DIB_RGB_COLORS);
   context->texture_unmap(context, transfer);
}

struct frame {
   struct pipe_screen *screen;
   struct pipe_fence_handle *fence;
   HANDLE event;
};

static struct util_queue frames;
static once_flag frames_once = ONCE_FLAG_INIT;

static void
frames_init(void)
{
   util_queue_init(&frames, "frames", 8, 1, UTIL_QUEUE_INIT_RESIZE_IF_FULL, NULL);
}

static void
frame_finish(void *job, void *gdata, int thread_index)
{
   struct frame *frame = job;
   struct pipe_screen *screen = frame->screen;

   screen->fence_finish(screen, NULL, frame->fence, OS_TIMEOUT_INFINITE);
   SetEvent(frame->event);
   CloseHandle(frame->event);
   screen->fence_reference(screen, &frame->fence, NULL);
   free(frame);
}

bool
freedreno_libernt_signal(struct pipe_context *context, HANDLE event)
{
   struct frame *frame = calloc(1, sizeof(*frame));

   if (!frame)
      return false;
   frame->screen = context->screen;
   context->flush(context, &frame->fence, PIPE_FLUSH_END_OF_FRAME);
   if (!frame->fence ||
       !DuplicateHandle(GetCurrentProcess(), event, GetCurrentProcess(),
                        &frame->event, EVENT_MODIFY_STATE, FALSE, 0)) {
      frame->screen->fence_reference(frame->screen, &frame->fence, NULL);
      free(frame);
      return false;
   }

   call_once(&frames_once, frames_init);
   if (util_queue_is_initialized(&frames))
      util_queue_add_job(&frames, frame, NULL, frame_finish, NULL, 0);
   else
      frame_finish(frame, NULL, 0);
   return true;
}
