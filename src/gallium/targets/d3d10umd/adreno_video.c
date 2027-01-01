/*
 * PROJECT:     LiberNT Direct3D user-mode driver for Qualcomm Adreno
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     The video hardware beside the GPU, through its kernel driver
 * COPYRIGHT:   Copyright 2026 LiberNT Team
 */

#include <assert.h>

#include <windows.h>
#include <winioctl.h>

#include "pipe/p_context.h"
#include "pipe/p_screen.h"
#include "util/format/u_format.h"
#include "util/os_memory.h"
#include "util/os_time.h"
#include "util/u_inlines.h"
#include "util/u_math.h"
#include "util/u_memory.h"
#include "freedreno/libernt/freedreno_libernt_public.h"

#include "VideoHardware.h"
#include <drivers/qcomvenus.h>

static const ULONG codecs[VIDEO_CODEC_COUNT] = {
   [VIDEO_CODEC_H264] = QCOM_VENUS_H264,
   [VIDEO_CODEC_HEVC] = QCOM_VENUS_HEVC,
   [VIDEO_CODEC_VP9] = QCOM_VENUS_VP9,
};

/* An open file is one decoder. */
static HANDLE
open_device(void)
{
   return CreateFileW(L"\\\\.\\QcomVenus", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                      OPEN_EXISTING, 0, NULL);
}

bool
video_hardware_limits(enum video_codec codec, struct video_limits *limits)
{
   const HANDLE device = open_device();
   QCOM_VENUS_QUERY query;
   DWORD bytes = 0;
   bool found;

   assert(codec < VIDEO_CODEC_COUNT);
   if (device == INVALID_HANDLE_VALUE)
      return false;
   found = DeviceIoControl(device, IOCTL_QCOM_VENUS_QUERY, NULL, 0, &query, sizeof query, &bytes, NULL) &&
           bytes == sizeof query && (query.Codecs & codecs[codec]);
   CloseHandle(device);
   if (!found)
      return false;
   limits->max_width = query.MaximumWidth;
   limits->max_height = query.MaximumHeight;
   return true;
}

struct video_hardware *
video_hardware_open(enum video_codec codec, unsigned width, unsigned height, struct video_layout *layout)
{
   const HANDLE device = open_device();
   QCOM_VENUS_LAYOUT result;
   QCOM_VENUS_OPEN open;
   DWORD bytes = 0;

   assert(codec < VIDEO_CODEC_COUNT);
   if (device == INVALID_HANDLE_VALUE)
      return NULL;
   open.Codec = codecs[codec];
   open.Width = width;
   open.Height = height;
   open.BitsPerSample = 8;
   if (!DeviceIoControl(device, IOCTL_QCOM_VENUS_OPEN, &open, sizeof open, &result, sizeof result, &bytes, NULL) ||
       bytes != sizeof result) {
      CloseHandle(device);
      return NULL;
   }
   layout->pitch = result.Pitch;
   layout->chroma_offset = result.ChromaOffset;
   layout->picture_bytes = result.PictureBytes;
   layout->input_bytes = result.InputBytes;
   layout->field_bytes = result.FieldBytes;
   layout->field_chroma_offset = result.FieldChromaOffset;
   return (struct video_hardware *)device;
}

enum video_result
video_hardware_decode(struct video_hardware *hardware, const struct video_layout *layout, const void *input,
                      size_t input_bytes, void *picture)
{
   const size_t room = MAX2(layout->picture_bytes, 2 * (size_t)layout->field_bytes);
   DWORD bytes = 0;

   if (DeviceIoControl((HANDLE)hardware, IOCTL_QCOM_VENUS_DECODE, (void *)input, (DWORD)input_bytes, picture,
                       (DWORD)room, &bytes, NULL))
      return bytes == layout->picture_bytes ? VIDEO_DECODED : VIDEO_DECODED_FIELDS;
   return GetLastError() == ERROR_NO_DATA_DETECTED ? VIDEO_NO_PICTURE : VIDEO_FAILED;
}

void
video_hardware_close(struct video_hardware *hardware)
{
   CloseHandle((HANDLE)hardware);
}

/* Brightness and colour of the upper and the lower field */
#define WEAVER_PLANES 4

struct video_weaver
{
   void *picture;
   struct pipe_resource *fields[WEAVER_PLANES];
   struct pipe_resource *rows[WEAVER_PLANES];
};

struct video_weaver *
video_weaver_create(struct pipe_context *pipe, const struct video_layout *layout, unsigned width, unsigned height,
                    void *fields)
{
   struct freedreno_libernt_image from[WEAVER_PLANES], to[WEAVER_PLANES];
   struct video_weaver *weaver = CALLOC_STRUCT(video_weaver);
   /* The stride of the lower field goes on after its last row. */
   const size_t bytes = align(layout->picture_bytes + layout->pitch, 4096);

   assert(layout->field_bytes && !(width & 15) && !(height & 31));
   if (!weaver)
      return NULL;
   weaver->picture = os_malloc_aligned(bytes, 4096);
   for (unsigned i = 0; i < WEAVER_PLANES; i++) {
      const unsigned chroma = i & 1, lower = i >> 1;
      const struct pipe_resource templ = {
         .target = PIPE_TEXTURE_2D,
         .format = chroma ? PIPE_FORMAT_R8G8_UNORM : PIPE_FORMAT_Y8_UNORM,
         .width0 = width >> chroma,
         .height0 = height >> (1 + chroma),
         .depth0 = 1,
         .array_size = 1,
         .bind = PIPE_BIND_SAMPLER_VIEW,
      };

      from[i] = (struct freedreno_libernt_image) {
         .templ = templ,
         .offset = lower * layout->field_bytes + chroma * layout->field_chroma_offset,
         .stride = layout->pitch,
         .compressed = true,
      };
      /* Every second row of the picture */
      to[i] = (struct freedreno_libernt_image) {
         .templ = templ,
         .offset = lower * layout->pitch + chroma * layout->chroma_offset,
         .stride = 2 * layout->pitch,
      };
      to[i].templ.bind = PIPE_BIND_RENDER_TARGET;
      if (!chroma)
         to[i].templ.format = PIPE_FORMAT_R8_UNORM;
   }
   if (weaver->picture &&
       freedreno_libernt_import_images(pipe->screen, fields, 2 * layout->field_bytes, from, WEAVER_PLANES, weaver->fields) &&
       freedreno_libernt_import_images(pipe->screen, weaver->picture, bytes, to, WEAVER_PLANES, weaver->rows))
      return weaver;
   video_weaver_destroy(weaver);
   return NULL;
}

const void *
video_weaver_run(struct video_weaver *weaver, struct pipe_context *pipe)
{
   struct pipe_screen *screen = pipe->screen;
   struct pipe_fence_handle *fence = NULL;
   bool done;

   for (unsigned i = 0; i < WEAVER_PLANES; i++) {
      struct pipe_resource *from = weaver->fields[i], *to = weaver->rows[i];
      struct pipe_blit_info blit = {
         .dst = { .resource = to, .format = to->format },
         .src = { .resource = from, .format = from->format },
         .mask = util_format_get_mask(to->format),
         .filter = PIPE_TEX_FILTER_NEAREST,
      };

      u_box_2d(0, 0, to->width0, to->height0, &blit.dst.box);
      blit.src.box = blit.dst.box;
      pipe->blit(pipe, &blit);
   }
   pipe->flush(pipe, &fence, 0);
   if (!fence)
      return NULL;
   done = screen->fence_finish(screen, pipe, fence, OS_TIMEOUT_INFINITE);
   screen->fence_reference(screen, &fence, NULL);
   return done ? weaver->picture : NULL;
}

void
video_weaver_destroy(struct video_weaver *weaver)
{
   for (unsigned i = 0; i < WEAVER_PLANES; i++) {
      pipe_resource_reference(&weaver->fields[i], NULL);
      pipe_resource_reference(&weaver->rows[i], NULL);
   }
   os_free_aligned(weaver->picture);
   FREE(weaver);
}
