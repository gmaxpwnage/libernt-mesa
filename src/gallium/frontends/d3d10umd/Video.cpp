/*
 * Copyright 2026 LiberNT
 * SPDX-License-Identifier: MIT
 */

/*
 * Video.cpp --
 *    The video processor of Direct3D 11: converts, scales and blends pictures.
 */

#include "Video.h"

#include <new>

#include "Order.h"
#include "Query.h"
#include "Shader.h"
#include "State.h"
#include "VideoDecoder.h"

#include "ShaderNIRCore.h"

#include "compiler/nir/nir_builder.h"
#include "util/format/u_format.h"
#include "util/u_sampler.h"
#include "util/u_upload_mgr.h"

#define VIDEO_STREAMS 8
#define VIDEO_GROUP_SIZE 8

enum VideoInput
{
   VIDEO_INPUT_RGB,
   VIDEO_INPUT_NV12,
   VIDEO_INPUT_YUY2,
   VIDEO_INPUT_COUNT,
};

enum VideoOutput
{
   VIDEO_OUTPUT_COLOR,
   VIDEO_OUTPUT_CHROMA,
   VIDEO_OUTPUT_COUNT,
};

struct VideoShaders
{
   void *handles[VIDEO_INPUT_COUNT][VIDEO_OUTPUT_COUNT][2];
   void *sampler;
};

struct VideoFormat
{
   VideoInput input;
   enum pipe_format format;
   unsigned bits;
};

struct VideoSpace
{
   bool ycbcr;
   bool studio;
   float kr, kb;
   /* Where the chroma samples are, in luma samples from the center of the group they belong to. */
   float chroma_x, chroma_y;
};

/* What the application set: the old structure leaves the kind of colors to the format. */
struct VideoSpaceSetting
{
   bool explicit_space;
   D3D11_1DDI_VIDEO_PROCESSOR_COLOR_SPACE loose;
   VideoSpace space;
};

/* Rows that are multiplied with a color and one. */
struct VideoMatrix
{
   float m[3][4];
};

/* The layout of the constant buffer. */
struct VideoParameters
{
   VideoMatrix color;
   float source_x[4];
   float source_y[4];
   float luma_clamp[4];
   float chroma_clamp[4];
   float chroma_offset[2];
   float alpha;
   float pixel_alpha;
   int32_t area[4];
   int32_t luma_limit[4];
   float luma_size[4];
};

struct VideoStream
{
   bool source_enable, dest_enable, alpha_enable, rotation_enable, mirror_enable;
   bool mirror_x, mirror_y;
   RECT source, dest;
   float alpha;
   D3D11_1DDI_VIDEO_PROCESSOR_ROTATION rotation;
   VideoSpaceSetting space;
};

struct VideoProcessor
{
   bool target_enable;
   RECT target;
   bool background_ycbcr;
   float background[4];
   VideoSpaceSetting space;
   VideoStream streams[VIDEO_STREAMS];
};

struct VideoView
{
   Resource *resource;
   unsigned level;
   unsigned layer;
   struct pipe_sampler_view *planes[2];
};

static inline VideoProcessor *
CastVideoProcessor(D3D11_1DDI_HVIDEOPROCESSOR hProcessor)
{
   return static_cast<VideoProcessor *>(hProcessor.pDrvPrivate);
}

static inline VideoStream *
CastVideoStream(D3D11_1DDI_HVIDEOPROCESSOR hProcessor, UINT Index)
{
   return Index < VIDEO_STREAMS ? &CastVideoProcessor(hProcessor)->streams[Index] : NULL;
}

static bool
TranslateVideoFormat(DXGI_FORMAT Format, VideoFormat *format)
{
   switch (Format) {
   case DXGI_FORMAT_NV12:
      *format = { VIDEO_INPUT_NV12, PIPE_FORMAT_R8_UNORM, 8 };
      return true;
   case DXGI_FORMAT_YUY2:
      *format = { VIDEO_INPUT_YUY2, PIPE_FORMAT_R8G8B8A8_UNORM, 8 };
      return true;
   case DXGI_FORMAT_R8G8B8A8_TYPELESS:
   case DXGI_FORMAT_R8G8B8A8_UNORM:
   case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
      *format = { VIDEO_INPUT_RGB, PIPE_FORMAT_R8G8B8A8_UNORM, 8 };
      return true;
   case DXGI_FORMAT_B8G8R8A8_TYPELESS:
   case DXGI_FORMAT_B8G8R8A8_UNORM:
   case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
      *format = { VIDEO_INPUT_RGB, PIPE_FORMAT_B8G8R8A8_UNORM, 8 };
      return true;
   case DXGI_FORMAT_B8G8R8X8_TYPELESS:
   case DXGI_FORMAT_B8G8R8X8_UNORM:
   case DXGI_FORMAT_B8G8R8X8_UNORM_SRGB:
      *format = { VIDEO_INPUT_RGB, PIPE_FORMAT_B8G8R8X8_UNORM, 8 };
      return true;
   case DXGI_FORMAT_R10G10B10A2_TYPELESS:
   case DXGI_FORMAT_R10G10B10A2_UNORM:
      *format = { VIDEO_INPUT_RGB, PIPE_FORMAT_R10G10B10A2_UNORM, 10 };
      return true;
   case DXGI_FORMAT_R16G16B16A16_TYPELESS:
   case DXGI_FORMAT_R16G16B16A16_FLOAT:
      *format = { VIDEO_INPUT_RGB, PIPE_FORMAT_R16G16B16A16_FLOAT, 8 };
      return true;
   default:
      return false;
   }
}

static bool
VideoSupported(const Device *pDevice)
{
   const struct pipe_screen *screen = pDevice->screen;

   return screen->caps.accelerated && screen->caps.compute &&
          screen->shader_caps[MESA_SHADER_COMPUTE].max_shader_images &&
          screen->shader_caps[MESA_SHADER_COMPUTE].max_sampler_views >= 2;
}

UINT
VideoFormatSupport(const Device *pDevice, DXGI_FORMAT Format)
{
   struct pipe_screen *screen = pDevice->screen;
   VideoFormat format;
   UINT support = 0;

   if (!VideoSupported(pDevice) || !TranslateVideoFormat(Format, &format))
      return 0;
   if (screen->is_format_supported(screen, format.format, PIPE_TEXTURE_2D, 0, 0, PIPE_BIND_SAMPLER_VIEW))
      support |= D3D11_1DDI_FORMAT_SUPPORT_VIDEO_PROCESSOR_INPUT;
   if (format.input != VIDEO_INPUT_YUY2 &&
       screen->is_format_supported(screen, format.format, PIPE_TEXTURE_2D, 0, 0,
                                   PIPE_BIND_SHADER_IMAGE | PIPE_BIND_RENDER_TARGET))
      support |= D3D11_1DDI_FORMAT_SUPPORT_VIDEO_PROCESSOR_OUTPUT;
   if (VideoDecoderOutput(Format))
      support |= D3D11_1DDI_FORMAT_SUPPORT_DECODER_OUTPUT;
   return support;
}

static VideoSpace
MakeSpace(bool ycbcr, bool studio, float kr, float kb, bool left, bool top)
{
   /* A group of samples is two wide and two high, so its first ones are half a sample from the center. */
   return { ycbcr, studio, kr, kb, left ? -0.5f : 0.0f, top ? -0.5f : 0.0f };
}

#define BT601 0.299f, 0.114f
#define BT709 0.2126f, 0.0722f
#define BT2020 0.2627f, 0.0593f

/* Returns the group of spaces which only differ in range, matrix and chroma position, or 0. */
static unsigned
TranslateSpace(D3DDDI_COLOR_SPACE_TYPE type, VideoSpace *space)
{
   enum { SDR = 1, LINEAR, SDR_2020, PQ, HLG, G24, G24_2020 };

   switch (type) {
   case D3DDDI_COLOR_SPACE_RGB_FULL_G22_NONE_P709:
      *space = MakeSpace(false, false, BT709, true, false);
      return SDR;
   case D3DDDI_COLOR_SPACE_RGB_FULL_G10_NONE_P709:
      *space = MakeSpace(false, false, BT709, true, false);
      return LINEAR;
   case D3DDDI_COLOR_SPACE_RGB_STUDIO_G22_NONE_P709:
      *space = MakeSpace(false, true, BT709, true, false);
      return SDR;
   case D3DDDI_COLOR_SPACE_RGB_STUDIO_G22_NONE_P2020:
      *space = MakeSpace(false, true, BT2020, true, false);
      return SDR_2020;
   case D3DDDI_COLOR_SPACE_YCBCR_FULL_G22_NONE_P709_X601:
      *space = MakeSpace(true, false, BT601, false, false);
      return SDR;
   case D3DDDI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P601:
      *space = MakeSpace(true, true, BT601, true, false);
      return SDR;
   case D3DDDI_COLOR_SPACE_YCBCR_FULL_G22_LEFT_P601:
      *space = MakeSpace(true, false, BT601, true, false);
      return SDR;
   case D3DDDI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P709:
      *space = MakeSpace(true, true, BT709, true, false);
      return SDR;
   case D3DDDI_COLOR_SPACE_YCBCR_FULL_G22_LEFT_P709:
      *space = MakeSpace(true, false, BT709, true, false);
      return SDR;
   case D3DDDI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P2020:
      *space = MakeSpace(true, true, BT2020, true, false);
      return SDR_2020;
   case D3DDDI_COLOR_SPACE_YCBCR_FULL_G22_LEFT_P2020:
      *space = MakeSpace(true, false, BT2020, true, false);
      return SDR_2020;
   case D3DDDI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020:
      *space = MakeSpace(false, false, BT2020, true, false);
      return PQ;
   case D3DDDI_COLOR_SPACE_YCBCR_STUDIO_G2084_LEFT_P2020:
      *space = MakeSpace(true, true, BT2020, true, false);
      return PQ;
   case D3DDDI_COLOR_SPACE_RGB_STUDIO_G2084_NONE_P2020:
      *space = MakeSpace(false, true, BT2020, true, false);
      return PQ;
   case D3DDDI_COLOR_SPACE_YCBCR_STUDIO_G22_TOPLEFT_P2020:
      *space = MakeSpace(true, true, BT2020, true, true);
      return SDR_2020;
   case D3DDDI_COLOR_SPACE_YCBCR_STUDIO_G2084_TOPLEFT_P2020:
      *space = MakeSpace(true, true, BT2020, true, true);
      return PQ;
   case D3DDDI_COLOR_SPACE_RGB_FULL_G22_NONE_P2020:
      *space = MakeSpace(false, false, BT2020, true, false);
      return SDR_2020;
   case D3DDDI_COLOR_SPACE_YCBCR_STUDIO_GHLG_TOPLEFT_P2020:
      *space = MakeSpace(true, true, BT2020, true, true);
      return HLG;
   case D3DDDI_COLOR_SPACE_YCBCR_FULL_GHLG_TOPLEFT_P2020:
      *space = MakeSpace(true, false, BT2020, true, true);
      return HLG;
   case D3DDDI_COLOR_SPACE_RGB_STUDIO_G24_NONE_P709:
      *space = MakeSpace(false, true, BT709, true, false);
      return G24;
   case D3DDDI_COLOR_SPACE_RGB_STUDIO_G24_NONE_P2020:
      *space = MakeSpace(false, true, BT2020, true, false);
      return G24_2020;
   case D3DDDI_COLOR_SPACE_YCBCR_STUDIO_G24_LEFT_P709:
      *space = MakeSpace(true, true, BT709, true, false);
      return G24;
   case D3DDDI_COLOR_SPACE_YCBCR_STUDIO_G24_LEFT_P2020:
      *space = MakeSpace(true, true, BT2020, true, false);
      return G24_2020;
   case D3DDDI_COLOR_SPACE_YCBCR_STUDIO_G24_TOPLEFT_P2020:
      *space = MakeSpace(true, true, BT2020, true, true);
      return G24_2020;
   default:
      return 0;
   }
}

/* A format decides between RGB and YCbCr, even if the application named a space of the other kind. */
static VideoSpace
FormatSpace(const VideoSpaceSetting &setting, bool ycbcr)
{
   if (setting.explicit_space) {
      if (setting.space.ycbcr == ycbcr)
         return setting.space;
      return ycbcr ? MakeSpace(true, true, BT601, true, false) : MakeSpace(false, false, BT709, true, false);
   }

   const D3D11_1DDI_VIDEO_PROCESSOR_COLOR_SPACE &loose = setting.loose;
   const bool studio = ycbcr ? loose.Nominal_Range != D3D11_1DDI_VIDEO_PROCESSOR_NOMINAL_RANGE_0_255 : loose.RGB_Range;
   return loose.YCbCr_Matrix ? MakeSpace(ycbcr, studio, BT709, true, false) :
                               MakeSpace(ycbcr, studio, BT601, true, false);
}

static VideoMatrix
Multiply(const VideoMatrix &a, const VideoMatrix &b)
{
   VideoMatrix result;

   for (unsigned row = 0; row < 3; row++) {
      for (unsigned column = 0; column < 4; column++) {
         result.m[row][column] = column == 3 ? a.m[row][3] : 0.0f;
         for (unsigned i = 0; i < 3; i++)
            result.m[row][column] += a.m[row][i] * b.m[i][column];
      }
   }
   return result;
}

struct VideoRange
{
   float black, white, middle, chroma;
};

/* The codes that stand for 0 and 1, for no color difference and the span of the differences. */
static VideoRange
GetRange(const VideoSpace &space, unsigned bits)
{
   const float code = (float)(1u << (bits - 8)) / (float)((1u << bits) - 1);

   if (space.studio)
      return { 16.0f * code, 235.0f * code, 128.0f * code, 224.0f * code };
   return { 0.0f, 1.0f, 128.0f * code, 1.0f };
}

static VideoMatrix
ToRgb(const VideoSpace &space, unsigned bits)
{
   const VideoRange range = GetRange(space, bits);
   const float scale = 1.0f / (range.white - range.black), chroma = 1.0f / range.chroma;
   const float kg = 1.0f - space.kr - space.kb;
   const VideoMatrix levels = { {
      { scale, 0, 0, -range.black * scale },
      { 0, scale, 0, -range.black * scale },
      { 0, 0, scale, -range.black * scale },
   } };
   const VideoMatrix differences = { {
      { scale, 0, 0, -range.black * scale },
      { 0, chroma, 0, -range.middle * chroma },
      { 0, 0, chroma, -range.middle * chroma },
   } };
   const VideoMatrix colors = { {
      { 1, 0, 2 * (1 - space.kr), 0 },
      { 1, -2 * space.kb * (1 - space.kb) / kg, -2 * space.kr * (1 - space.kr) / kg, 0 },
      { 1, 2 * (1 - space.kb), 0, 0 },
   } };

   return space.ycbcr ? Multiply(colors, differences) : levels;
}

static VideoMatrix
FromRgb(const VideoSpace &space, unsigned bits)
{
   const VideoRange range = GetRange(space, bits);
   const float scale = range.white - range.black;
   const float kg = 1.0f - space.kr - space.kb;
   const float u = 0.5f / (1.0f - space.kb), v = 0.5f / (1.0f - space.kr);
   const VideoMatrix levels = { {
      { scale, 0, 0, range.black },
      { 0, scale, 0, range.black },
      { 0, 0, scale, range.black },
   } };
   const VideoMatrix differences = { {
      { scale, 0, 0, range.black },
      { 0, range.chroma, 0, range.middle },
      { 0, 0, range.chroma, range.middle },
   } };
   const VideoMatrix colors = { {
      { space.kr, kg, space.kb, 0 },
      { -space.kr * u, -kg * u, (1 - space.kb) * u, 0 },
      { (1 - space.kr) * v, -kg * v, -space.kb * v, 0 },
   } };

   return space.ycbcr ? Multiply(differences, colors) : levels;
}

static nir_def *
LoadParameter(nir_builder *b, size_t offset)
{
   return nir_load_ubo(b, 4, 32, nir_imm_int(b, 0), nir_imm_int(b, (int)offset), .access = ACCESS_CAN_REORDER,
                       .align_mul = 16, .align_offset = 0, .range_base = 0, .range = sizeof(VideoParameters));
}
#define PARAMETER(b, field) LoadParameter(b, offsetof(VideoParameters, field))

static nir_def *
SamplePlane(nir_builder *b, unsigned plane, nir_def *position, nir_def *limits)
{
   nir_def *clamped = nir_fmin(b, nir_fmax(b, position, nir_channels(b, limits, 0x3)), nir_channels(b, limits, 0xc));

   return nir_build_tex(b, nir_texop_txl, .coord = clamped, .lod = nir_imm_float(b, 0.0f), .texture_index = plane,
                        .sampler_index = 0, .dim = GLSL_SAMPLER_DIM_2D, .dest_type = nir_type_float32);
}

/* A texel of the texture holds two luma samples, in its first and its third component. */
static nir_def *
FetchPackedLuma(nir_builder *b, nir_def *x, nir_def *y)
{
   nir_def *texel = nir_build_tex(b, nir_texop_txf, .coord = nir_vec2(b, nir_ushr_imm(b, x, 1), y),
                                  .lod = nir_imm_int(b, 0), .texture_index = 0, .dim = GLSL_SAMPLER_DIM_2D,
                                  .dest_type = nir_type_float32);

   return nir_bcsel(b, nir_test_mask(b, x, 1), nir_channel(b, texel, 2), nir_channel(b, texel, 0));
}

static nir_def *
SamplePackedLuma(nir_builder *b, nir_def *position)
{
   nir_def *limits = PARAMETER(b, luma_limit);
   nir_def *texels = nir_fadd_imm(b, nir_fmul(b, position, nir_channels(b, PARAMETER(b, luma_size), 0x3)), -0.5);
   nir_def *base = nir_ffloor(b, texels);
   nir_def *weight = nir_fsub(b, texels, base);
   nir_def *first = nir_f2i32(b, base), *second = nir_iadd_imm(b, first, 1);
   nir_def *lower = nir_channels(b, limits, 0x3), *upper = nir_channels(b, limits, 0xc);
   nir_def *rows[2];

   first = nir_iclamp(b, first, lower, upper);
   second = nir_iclamp(b, second, lower, upper);
   for (unsigned i = 0; i < 2; i++) {
      nir_def *y = nir_channel(b, i ? second : first, 1);
      rows[i] = nir_flrp(b, FetchPackedLuma(b, nir_channel(b, first, 0), y),
                         FetchPackedLuma(b, nir_channel(b, second, 0), y), nir_channel(b, weight, 0));
   }
   return nir_flrp(b, rows[0], rows[1], nir_channel(b, weight, 1));
}

static void *
CreateVideoShader(Device *pDevice, VideoInput input, VideoOutput output, bool blend)
{
   struct pipe_context *pipe = pDevice->pipe;
   struct pipe_screen *screen = pipe->screen;
   nir_builder builder = nir_builder_init_simple_shader(MESA_SHADER_COMPUTE,
                                                        screen->nir_options[MESA_SHADER_COMPUTE],
                                                        "video processor");
   nir_builder *b = &builder;

   b->shader->info.workgroup_size[0] = VIDEO_GROUP_SIZE;
   b->shader->info.workgroup_size[1] = VIDEO_GROUP_SIZE;
   b->shader->info.workgroup_size[2] = 1;

   nir_def *area = PARAMETER(b, area);
   nir_def *place = nir_iadd(b, nir_imul_imm(b, nir_channels(b, nir_load_workgroup_id(b), 0x3), VIDEO_GROUP_SIZE),
                             nir_channels(b, nir_load_local_invocation_id(b), 0x3));
   nir_def *pixel = nir_iadd(b, place, nir_channels(b, area, 0x3));

   nir_push_if(b, nir_ball(b, nir_ilt(b, pixel, nir_channels(b, area, 0xc))));
   {
      nir_def *center = nir_fadd_imm(b, nir_i2f32(b, pixel), 0.5);
      nir_def *point = nir_vec3(b, nir_channel(b, center, 0), nir_channel(b, center, 1), nir_imm_float(b, 1.0f));
      nir_def *position = nir_vec2(b, nir_fdot3(b, nir_trim_vector(b, PARAMETER(b, source_x), 3), point),
                                   nir_fdot3(b, nir_trim_vector(b, PARAMETER(b, source_y), 3), point));
      nir_def *options = PARAMETER(b, chroma_offset);
      nir_def *alpha = nir_channel(b, options, 2);
      nir_def *source;

      if (input == VIDEO_INPUT_RGB) {
         source = SamplePlane(b, 0, position, PARAMETER(b, luma_clamp));
         alpha = nir_fmul(b, alpha, nir_flrp(b, nir_imm_float(b, 1.0f), nir_channel(b, source, 3),
                                             nir_channel(b, options, 3)));
      } else {
         const bool packed = input == VIDEO_INPUT_YUY2;
         nir_def *moved = nir_fadd(b, position, nir_channels(b, options, 0x3));
         nir_def *chroma = SamplePlane(b, packed ? 0 : 1, moved, PARAMETER(b, chroma_clamp));
         nir_def *luma = packed ? SamplePackedLuma(b, position) :
                                  SamplePlane(b, 0, position, PARAMETER(b, luma_clamp));

         source = nir_vec3(b, nir_channel(b, luma, 0), nir_channel(b, chroma, packed ? 1 : 0),
                           nir_channel(b, chroma, packed ? 3 : 1));
      }

      nir_def *one = nir_imm_float(b, 1.0f);
      nir_def *value = nir_vec4(b, nir_channel(b, source, 0), nir_channel(b, source, 1), nir_channel(b, source, 2), one);
      nir_def *color[3];
      for (unsigned i = 0; i < 3; i++)
         color[i] = nir_fdot4(b, value, LoadParameter(b, offsetof(VideoParameters, color) + i * sizeof(float[4])));

      nir_def *result = output == VIDEO_OUTPUT_CHROMA ? nir_vec4(b, color[1], color[2], color[0], one) :
                                                        nir_vec4(b, color[0], color[1], color[2], one);
      nir_def *zero = nir_imm_int(b, 0);
      nir_def *at = nir_vec4(b, nir_channel(b, pixel, 0), nir_channel(b, pixel, 1), zero, zero);

      if (blend) {
         nir_def *old = nir_image_load(b, 4, 32, zero, at, zero, zero, .image_dim = GLSL_SAMPLER_DIM_2D,
                                       .image_array = false, .format = PIPE_FORMAT_NONE, .access = ACCESS_COHERENT,
                                       .dest_type = nir_type_float32);
         result = nir_vector_insert_imm(b, nir_flrp(b, old, result, alpha), one, 3);
      }
      nir_image_store(b, zero, at, zero, result, zero, .image_dim = GLSL_SAMPLER_DIM_2D, .image_array = false,
                      .format = PIPE_FORMAT_NONE, .access = ACCESS_COHERENT, .src_type = nir_type_float32);
   }
   nir_pop_if(b, NULL);

   ShaderNIRFinalize(screen, b->shader, input == VIDEO_INPUT_NV12 ? 2 : 1, 1, 1, 0, 0, 1);

   struct pipe_compute_state state = {};
   state.ir_type = PIPE_SHADER_IR_NIR;
   state.prog = b->shader;
   return pipe->create_compute_state(pipe, &state);
}

static VideoShaders *
GetVideoShaders(Device *pDevice)
{
   struct pipe_context *pipe = pDevice->pipe;

   if (pDevice->video)
      return pDevice->video;

   VideoShaders *shaders = CALLOC_STRUCT(VideoShaders);
   if (!shaders)
      return NULL;

   struct pipe_sampler_state sampler = {};
   sampler.wrap_s = PIPE_TEX_WRAP_CLAMP_TO_EDGE;
   sampler.wrap_t = PIPE_TEX_WRAP_CLAMP_TO_EDGE;
   sampler.wrap_r = PIPE_TEX_WRAP_CLAMP_TO_EDGE;
   sampler.min_img_filter = PIPE_TEX_FILTER_LINEAR;
   sampler.mag_img_filter = PIPE_TEX_FILTER_LINEAR;
   sampler.min_mip_filter = PIPE_TEX_MIPFILTER_NONE;
   shaders->sampler = pipe->create_sampler_state(pipe, &sampler);
   if (!shaders->sampler) {
      FREE(shaders);
      return NULL;
   }
   pDevice->video = shaders;
   return shaders;
}

void
DestroyVideoState(Device *pDevice)
{
   struct pipe_context *pipe = pDevice->pipe;
   VideoShaders *shaders = pDevice->video;

   if (!shaders)
      return;
   for (unsigned i = 0; i < sizeof(shaders->handles) / sizeof(void *); i++) {
      void *handle = (&shaders->handles[0][0][0])[i];
      if (handle)
         pipe->delete_compute_state(pipe, handle);
   }
   pipe->delete_sampler_state(pipe, shaders->sampler);
   FREE(shaders);
   pDevice->video = NULL;
}

static bool
Intersect(RECT *rect, const RECT &other)
{
   rect->left = MAX2(rect->left, other.left);
   rect->top = MAX2(rect->top, other.top);
   rect->right = MIN2(rect->right, other.right);
   rect->bottom = MIN2(rect->bottom, other.bottom);
   return rect->left < rect->right && rect->top < rect->bottom;
}

/* The size of a picture in the samples of its first plane. */
static RECT
ViewRect(const VideoView *view)
{
   const struct pipe_resource *resource = view->resource->resource;
   const unsigned width = resource->width0 << (view->resource->Format == DXGI_FORMAT_YUY2);

   return { 0, 0, (LONG)u_minify(width, view->level), (LONG)u_minify(resource->height0, view->level) };
}

static bool
PrepareInput(struct pipe_context *pipe, VideoView *view, const VideoFormat &format)
{
   for (unsigned i = 0; i < (format.input == VIDEO_INPUT_NV12 ? 2u : 1u); i++) {
      struct pipe_resource *resource = i ? view->resource->chroma : view->resource->resource;
      struct pipe_sampler_view desc;

      if (view->planes[i] && view->planes[i]->texture == resource)
         continue;
      if (view->planes[i])
         pipe->sampler_view_release(pipe, view->planes[i]);
      u_sampler_view_default_template(&desc, resource, i ? PIPE_FORMAT_R8G8_UNORM : format.format);
      desc.target = PIPE_TEXTURE_2D;
      desc.u.tex.first_level = desc.u.tex.last_level = view->level;
      desc.u.tex.first_layer = desc.u.tex.last_layer = view->layer;
      view->planes[i] = pipe->create_sampler_view(pipe, resource, &desc);
      if (!view->planes[i])
         return false;
   }
   return true;
}

/* Maps the output's pixels to the input, whose unit is the whole picture. */
static void
MapPixels(const VideoStream &stream, const RECT &source, const RECT &dest, const RECT &picture, VideoParameters *p)
{
   const float width = dest.right - dest.left, height = dest.bottom - dest.top;
   /* The input is turned first and mirrored then, so the way back starts with the mirror. */
   float x[3] = { 1 / width, 0, -dest.left / width };
   float y[3] = { 0, 1 / height, -dest.top / height };

   if (stream.mirror_enable && stream.mirror_x)
      x[0] = -x[0], x[2] = 1 - x[2];
   if (stream.mirror_enable && stream.mirror_y)
      y[1] = -y[1], y[2] = 1 - y[2];

   const float *u = x, *v = y;
   bool flip_u = false, flip_v = false;
   switch (stream.rotation_enable ? stream.rotation : D3D11_1DDI_VIDEO_PROCESSOR_ROTATION_IDENTITY) {
   case D3D11_1DDI_VIDEO_PROCESSOR_ROTATION_90:
      u = y, v = x, flip_v = true;
      break;
   case D3D11_1DDI_VIDEO_PROCESSOR_ROTATION_180:
      flip_u = flip_v = true;
      break;
   case D3D11_1DDI_VIDEO_PROCESSOR_ROTATION_270:
      u = y, v = x, flip_u = true;
      break;
   default:
      break;
   }

   for (unsigned i = 0; i < 3; i++) {
      const float s = flip_u ? (i == 2) - u[i] : u[i], t = flip_v ? (i == 2) - v[i] : v[i];
      p->source_x[i] = (s * (source.right - source.left) + (i == 2 ? source.left : 0)) / picture.right;
      p->source_y[i] = (t * (source.bottom - source.top) + (i == 2 ? source.top : 0)) / picture.bottom;
   }
}

/* Pixels of the smaller plane become pixels of the picture. */
static void
MapChroma(const VideoSpace &space, VideoParameters *p)
{
   float *rows[2] = { p->source_x, p->source_y };

   for (float *row : rows) {
      row[2] += row[0] * space.chroma_x + row[1] * space.chroma_y;
      row[0] *= 2;
      row[1] *= 2;
   }
}

static void
ClampInput(const VideoFormat &format, const VideoSpace &space, const RECT &source, const RECT &picture, VideoParameters *p)
{
   const float width = picture.right, height = picture.bottom;
   const float half_x = 0.5f, half_y = 0.5f;
   const bool packed = format.input == VIDEO_INPUT_YUY2;
   /* Filtering must not reach the samples next to the source rectangle. */
   const float chroma_x = 1.0f, chroma_y = packed ? 0.5f : 1.0f;

   p->luma_clamp[0] = (source.left + half_x) / width;
   p->luma_clamp[1] = (source.top + half_y) / height;
   p->luma_clamp[2] = (source.right - half_x) / width;
   p->luma_clamp[3] = (source.bottom - half_y) / height;
   p->chroma_clamp[0] = (source.left / 2 * 2 + chroma_x) / width;
   p->chroma_clamp[1] = ((packed ? source.top : source.top / 2 * 2) + chroma_y) / height;
   p->chroma_clamp[2] = MAX2((align(source.right, 2) - chroma_x) / width, p->chroma_clamp[0]);
   p->chroma_clamp[3] = MAX2(((packed ? source.bottom : align(source.bottom, 2)) - chroma_y) / height, p->chroma_clamp[1]);
   p->chroma_offset[0] = -space.chroma_x / width;
   p->chroma_offset[1] = packed ? 0.0f : -space.chroma_y / height;
   p->luma_limit[0] = source.left;
   p->luma_limit[1] = source.top;
   p->luma_limit[2] = source.right - 1;
   p->luma_limit[3] = source.bottom - 1;
   p->luma_size[0] = width;
   p->luma_size[1] = height;
}

static bool
DrawPlane(Device *pDevice, VideoView *input, VideoView *output, VideoInput kind, enum pipe_format format, bool chroma,
          bool blend, const VideoParameters &parameters)
{
   struct pipe_context *pipe = pDevice->pipe;
   VideoShaders *shaders = GetVideoShaders(pDevice);

   if (!shaders)
      return false;
   void **shader = &shaders->handles[kind][chroma ? VIDEO_OUTPUT_CHROMA : VIDEO_OUTPUT_COLOR][blend];
   if (!*shader)
      *shader = CreateVideoShader(pDevice, kind, chroma ? VIDEO_OUTPUT_CHROMA : VIDEO_OUTPUT_COLOR, blend);
   if (!*shader)
      return false;

   struct pipe_constant_buffer constants = {};
   constants.buffer_size = sizeof(parameters);
   u_upload_data_ref(pipe->const_uploader, 0, sizeof(parameters),
                 MAX2(pipe->screen->caps.constant_buffer_offset_alignment, 16u), &parameters,
                 &constants.buffer_offset, &constants.buffer);
   if (!constants.buffer)
      return false;
   u_upload_unmap(pipe->const_uploader);

   struct pipe_image_view image = {};
   image.resource = chroma ? output->resource->chroma : output->resource->resource;
   image.format = format;
   image.access = image.shader_access = blend ? PIPE_IMAGE_ACCESS_READ_WRITE : PIPE_IMAGE_ACCESS_WRITE;
   image.u.tex.level = output->level;
   image.u.tex.first_layer = image.u.tex.last_layer = output->layer;
   image.u.tex.single_layer_view = true;

   const unsigned planes = kind == VIDEO_INPUT_NV12 ? 2 : 1;
   pipe->bind_compute_state(pipe, *shader);
   pipe->set_constant_buffer(pipe, MESA_SHADER_COMPUTE, 0, &constants);
   pipe->bind_sampler_states(pipe, MESA_SHADER_COMPUTE, 0, 1, &shaders->sampler);
   pipe->set_sampler_views(pipe, MESA_SHADER_COMPUTE, 0, planes, 0, input->planes);
   pipe->set_shader_images(pipe, MESA_SHADER_COMPUTE, 0, 1, 0, &image);

   struct pipe_grid_info grid = {};
   grid.block[0] = grid.block[1] = VIDEO_GROUP_SIZE;
   grid.block[2] = 1;
   grid.grid[0] = DIV_ROUND_UP(parameters.area[2] - parameters.area[0], VIDEO_GROUP_SIZE);
   grid.grid[1] = DIV_ROUND_UP(parameters.area[3] - parameters.area[1], VIDEO_GROUP_SIZE);
   grid.grid[2] = 1;
   pipe->launch_grid(pipe, &grid);
   if (pipe->memory_barrier)
      pipe->memory_barrier(pipe, PIPE_BARRIER_ALL);
   pipe_resource_reference(&constants.buffer, NULL);
   return true;
}

static void
RestoreCompute(D3D10DDI_HDEVICE hDevice)
{
   Device *pDevice = CastDevice(hDevice);
   struct pipe_context *pipe = pDevice->pipe;

   pipe->bind_compute_state(pipe, pDevice->bound_cs ? pDevice->bound_cs->handle : NULL);
   pipe->set_constant_buffer(pipe, MESA_SHADER_COMPUTE, 0, NULL);
   CsSetSamplers(hDevice, 0, 0, NULL);

   struct pipe_sampler_view *views[2] = {};
   pipe->set_sampler_views(pipe, MESA_SHADER_COMPUTE, 0, 2, 0, views);
   pDevice->sampler_views_dirty[MESA_SHADER_COMPUTE] = true;
   pDevice->uavs_dirty[MESA_SHADER_COMPUTE] = true;
   pDevice->bound_images[MESA_SHADER_COMPUTE] = MAX2(pDevice->bound_images[MESA_SHADER_COMPUTE], 1u);
}

static void
FillBackground(struct pipe_context *pipe, const VideoProcessor *processor, const VideoView *output,
               const VideoFormat &format, const VideoSpace &space, const RECT &target)
{
   const VideoSpace background = processor->background_ycbcr ? FormatSpace(processor->space, true) :
                                                               MakeSpace(false, false, BT709, true, false);
   const VideoMatrix matrix = Multiply(FromRgb(space, format.bits), ToRgb(background, 8));
   union pipe_color_union color = {};

   for (unsigned i = 0; i < 3; i++) {
      color.f[i] = matrix.m[i][3];
      for (unsigned j = 0; j < 3; j++)
         color.f[i] += matrix.m[i][j] * processor->background[j];
   }
   color.f[3] = 1.0f;

   for (unsigned plane = 0; plane < (space.ycbcr ? 2u : 1u); plane++) {
      struct pipe_surface surface = {};

      surface.texture = plane ? output->resource->chroma : output->resource->resource;
      surface.format = plane ? PIPE_FORMAT_R8G8_UNORM : format.format;
      surface.level = output->level;
      surface.first_layer = surface.last_layer = output->layer;
      if (plane) {
         color.f[0] = color.f[1];
         color.f[1] = color.f[2];
      }

      const LONG left = target.left >> plane, top = target.top >> plane;
      pipe->clear_render_target(pipe, &surface, &color, left, top,
                                ((target.right + plane) >> plane) - left,
                                ((target.bottom + plane) >> plane) - top, false);
   }
}

static HRESULT
DrawStream(Device *pDevice, const VideoStream &stream, VideoView *input, VideoView *output,
           const VideoFormat &format, const VideoSpace &space, const RECT &target)
{
   const RECT picture = ViewRect(input);
   RECT source = stream.source_enable ? stream.source : picture;
   const RECT dest = stream.dest_enable ? stream.dest : target;
   RECT area = target;
   VideoFormat input_format;

   if (!TranslateVideoFormat(input->resource->Format, &input_format))
      return E_INVALIDARG;
   if (dest.right <= dest.left || dest.bottom <= dest.top || !Intersect(&source, picture) || !Intersect(&area, dest))
      return S_OK;
   if (!PrepareInput(pDevice->pipe, input, input_format))
      return E_OUTOFMEMORY;

   const VideoSpace input_space = FormatSpace(stream.space, input_format.input != VIDEO_INPUT_RGB);
   const bool blend = stream.alpha_enable;
   VideoParameters parameters = {};

   parameters.color = Multiply(FromRgb(space, format.bits), ToRgb(input_space, input_format.bits));
   parameters.alpha = blend ? CLAMP(stream.alpha, 0.0f, 1.0f) : 1.0f;
   parameters.pixel_alpha = blend ? 1.0f : 0.0f;
   MapPixels(stream, source, dest, picture, &parameters);
   ClampInput(input_format, input_space, source, picture, &parameters);
   parameters.area[0] = area.left;
   parameters.area[1] = area.top;
   parameters.area[2] = area.right;
   parameters.area[3] = area.bottom;
   if (!DrawPlane(pDevice, input, output, input_format.input, format.format, false, blend, parameters))
      return E_OUTOFMEMORY;
   if (!space.ycbcr)
      return S_OK;

   MapChroma(space, &parameters);
   parameters.area[0] = area.left / 2;
   parameters.area[1] = area.top / 2;
   parameters.area[2] = DIV_ROUND_UP(area.right, 2);
   parameters.area[3] = DIV_ROUND_UP(area.bottom, 2);
   return DrawPlane(pDevice, input, output, input_format.input, PIPE_FORMAT_R8G8_UNORM, true, blend, parameters) ?
      S_OK : E_OUTOFMEMORY;
}

static HRESULT APIENTRY
VideoProcessorBlt(D3D10DDI_HDEVICE hDevice, D3D11_1DDI_HVIDEOPROCESSOR hProcessor,
                  D3D11_1DDI_HVIDEOPROCESSOROUTPUTVIEW hView, UINT, UINT StreamCount,
                  const D3D11_1DDI_VIDEO_PROCESSOR_STREAM *pStreams)
{
   LOG_ENTRYPOINT();

   Device *pDevice = CastDevice(hDevice);
   struct pipe_context *pipe = pDevice->pipe;
   const VideoProcessor *processor = CastVideoProcessor(hProcessor);
   VideoView *output = static_cast<VideoView *>(hView.pDrvPrivate);
   VideoFormat format;
   HRESULT hr = S_OK;

   if (StreamCount > VIDEO_STREAMS || !TranslateVideoFormat(output->resource->Format, &format))
      return E_INVALIDARG;

   const VideoSpace space = FormatSpace(processor->space, format.input != VIDEO_INPUT_RGB);
   RECT target = ViewRect(output);
   if (processor->target_enable && !Intersect(&target, processor->target))
      return S_OK;

   OrderFinish(pDevice);
   /* Predicates do not apply to video. */
   if (pDevice->pPredicate)
      pipe->render_condition(pipe, NULL, false, PIPE_RENDER_COND_WAIT);

   FillBackground(pipe, processor, output, format, space, target);
   for (UINT i = 0; i < StreamCount && SUCCEEDED(hr); i++) {
      VideoView *input = static_cast<VideoView *>(pStreams[i].hInputSurface.pDrvPrivate);
      if (pStreams[i].Enable && input)
         hr = DrawStream(pDevice, processor->streams[i], input, output, format, space, target);
   }

   RestoreCompute(hDevice);
   if (pDevice->pPredicate) {
      D3D10DDI_HQUERY hQuery = { pDevice->pPredicate };
      SetPredication(hDevice, hQuery, pDevice->PredicateValue);
   }
   return hr;
}

static SIZE_T APIENTRY
CalcPrivateVideoProcessorEnumSize(D3D10DDI_HDEVICE, const D3D11_1DDIARG_CREATEVIDEOPROCESSORENUM *)
{
   return 1;
}

static HRESULT APIENTRY
CreateVideoProcessorEnum(D3D10DDI_HDEVICE, const D3D11_1DDIARG_CREATEVIDEOPROCESSORENUM *,
                         D3D11_1DDI_HVIDEOPROCESSORENUM, D3D11_1DDI_HRTVIDEOPROCESSORENUM)
{
   return S_OK;
}

static void APIENTRY
DestroyVideoProcessorEnum(D3D10DDI_HDEVICE, D3D11_1DDI_HVIDEOPROCESSORENUM)
{
}

static void APIENTRY
CheckVideoProcessorFormat(D3D10DDI_HDEVICE hDevice, D3D11_1DDI_HVIDEOPROCESSORENUM, DXGI_FORMAT Format, UINT *pFlags)
{
   const UINT support = VideoFormatSupport(CastDevice(hDevice), Format);

   *pFlags = 0;
   if (support & D3D11_1DDI_FORMAT_SUPPORT_VIDEO_PROCESSOR_INPUT)
      *pFlags |= D3D11_1DDI_VIDEO_PROCESSOR_FORMAT_SUPPORT_INPUT;
   if (support & D3D11_1DDI_FORMAT_SUPPORT_VIDEO_PROCESSOR_OUTPUT)
      *pFlags |= D3D11_1DDI_VIDEO_PROCESSOR_FORMAT_SUPPORT_OUTPUT;
}

static void APIENTRY
CheckVideoProcessorFormatConversion(D3D10DDI_HDEVICE hDevice, D3D11_1DDI_HVIDEOPROCESSORENUM,
                                    D3DWDDM2_0DDI_CHECK_VIDEO_PROCESSOR_FORMAT_CONVERSION *pConversion)
{
   const Device *pDevice = CastDevice(hDevice);
   VideoFormat input, output;
   VideoSpace from, to;

   /* TODO: Conversions between primaries or transfer functions */
   pConversion->Supported =
      (VideoFormatSupport(pDevice, pConversion->InputFormat) & D3D11_1DDI_FORMAT_SUPPORT_VIDEO_PROCESSOR_INPUT) &&
      (VideoFormatSupport(pDevice, pConversion->OutputFormat) & D3D11_1DDI_FORMAT_SUPPORT_VIDEO_PROCESSOR_OUTPUT) &&
      TranslateVideoFormat(pConversion->InputFormat, &input) && TranslateVideoFormat(pConversion->OutputFormat, &output) &&
      TranslateSpace(pConversion->InputColorSpace, &from) &&
      TranslateSpace(pConversion->InputColorSpace, &from) == TranslateSpace(pConversion->OutputColorSpace, &to) &&
      from.ycbcr == (input.input != VIDEO_INPUT_RGB) && to.ycbcr == (output.input != VIDEO_INPUT_RGB);
}

static void APIENTRY
GetVideoProcessorCaps(D3D10DDI_HDEVICE, D3D11_1DDI_HVIDEOPROCESSORENUM, D3D11_1DDI_VIDEO_PROCESSOR_CAPS *pCaps)
{
   memset(pCaps, 0, sizeof *pCaps);
   pCaps->DeviceCaps = D3D11_1DDI_VIDEO_PROCESSOR_DEVICE_CAPS_RGB_RANGE_CONVERSION |
                       D3D11_1DDI_VIDEO_PROCESSOR_DEVICE_CAPS_YCbCr_MATRIX_CONVERSION |
                       D3D11_1DDI_VIDEO_PROCESSOR_DEVICE_CAPS_NOMINAL_RANGE;
   pCaps->FeatureCaps = D3D11_1DDI_VIDEO_PROCESSOR_FEATURE_CAPS_ROTATION |
                        D3D11_1DDI_VIDEO_PROCESSOR_FEATURE_CAPS_MIRROR |
                        D3D11_1DDI_VIDEO_PROCESSOR_FEATURE_CAPS_ALPHA_STREAM;
   pCaps->RateConversionCapsCount = 1;
   pCaps->MaxInputStreams = VIDEO_STREAMS;
   pCaps->MaxStreamStates = VIDEO_STREAMS;
}

static void APIENTRY
GetVideoProcessorRateConversionCaps(D3D10DDI_HDEVICE, D3D11_1DDI_HVIDEOPROCESSORENUM, UINT,
                                    D3D11_1DDI_VIDEO_PROCESSOR_RATE_CONVERSION_CAPS *pCaps)
{
   memset(pCaps, 0, sizeof *pCaps);
}

static void APIENTRY
GetVideoProcessorCustomRate(D3D10DDI_HDEVICE, D3D11_1DDI_HVIDEOPROCESSORENUM, UINT, UINT,
                            D3D11_1DDI_VIDEO_PROCESSOR_CUSTOM_RATE *pRate)
{
   memset(pRate, 0, sizeof *pRate);
}

static void APIENTRY
GetVideoProcessorFilterRange(D3D10DDI_HDEVICE, D3D11_1DDI_HVIDEOPROCESSORENUM, D3D11_1DDI_VIDEO_PROCESSOR_FILTER,
                             D3D11_1DDI_VIDEO_PROCESSOR_FILTER_RANGE *pRange)
{
   memset(pRange, 0, sizeof *pRange);
}

static SIZE_T APIENTRY
CalcPrivateVideoProcessorSize(D3D10DDI_HDEVICE, const D3D11_1DDIARG_CREATEVIDEOPROCESSOR *)
{
   return sizeof(VideoProcessor);
}

static HRESULT APIENTRY
CreateVideoProcessor(D3D10DDI_HDEVICE, const D3D11_1DDIARG_CREATEVIDEOPROCESSOR *, D3D11_1DDI_HVIDEOPROCESSOR hProcessor,
                     D3D11_1DDI_HRTVIDEOPROCESSOR)
{
   VideoProcessor *processor = CastVideoProcessor(hProcessor);

   memset(processor, 0, sizeof *processor);
   return S_OK;
}

static void APIENTRY
DestroyVideoProcessor(D3D10DDI_HDEVICE, D3D11_1DDI_HVIDEOPROCESSOR)
{
}

static void APIENTRY
SetOutputTargetRect(D3D10DDI_HDEVICE, D3D11_1DDI_HVIDEOPROCESSOR hProcessor, BOOL Enable, const RECT *pRect)
{
   VideoProcessor *processor = CastVideoProcessor(hProcessor);

   processor->target_enable = Enable;
   if (Enable)
      processor->target = *pRect;
}

static void APIENTRY
SetOutputBackgroundColor(D3D10DDI_HDEVICE, D3D11_1DDI_HVIDEOPROCESSOR hProcessor, BOOL YCbCr,
                         const D3D11_1DDI_VIDEO_COLOR *pColor)
{
   VideoProcessor *processor = CastVideoProcessor(hProcessor);

   processor->background_ycbcr = YCbCr;
   processor->background[0] = pColor->RGBA.R;
   processor->background[1] = pColor->RGBA.G;
   processor->background[2] = pColor->RGBA.B;
   processor->background[3] = pColor->RGBA.A;
}

static void APIENTRY
SetOutputColorSpace1(D3D10DDI_HDEVICE, D3D11_1DDI_HVIDEOPROCESSOR hProcessor, D3DDDI_COLOR_SPACE_TYPE ColorSpace)
{
   VideoSpaceSetting *setting = &CastVideoProcessor(hProcessor)->space;

   setting->explicit_space = TranslateSpace(ColorSpace, &setting->space) != 0;
}

static void APIENTRY
SetOutputColorSpace(D3D10DDI_HDEVICE, D3D11_1DDI_HVIDEOPROCESSOR hProcessor,
                    const D3D11_1DDI_VIDEO_PROCESSOR_COLOR_SPACE *pColorSpace)
{
   VideoSpaceSetting *setting = &CastVideoProcessor(hProcessor)->space;

   setting->explicit_space = false;
   setting->loose = *pColorSpace;
}

static void APIENTRY
SetOutputAlphaFillMode(D3D10DDI_HDEVICE, D3D11_1DDI_HVIDEOPROCESSOR, D3D11_1DDI_VIDEO_PROCESSOR_ALPHA_FILL_MODE, UINT)
{
}

static void APIENTRY
SetOutputConstriction(D3D10DDI_HDEVICE, D3D11_1DDI_HVIDEOPROCESSOR, BOOL, SIZE)
{
}

static void APIENTRY
SetOutputStereoMode(D3D10DDI_HDEVICE, D3D11_1DDI_HVIDEOPROCESSOR, BOOL)
{
}

static void APIENTRY
SetStreamFrameFormat(D3D10DDI_HDEVICE, D3D11_1DDI_HVIDEOPROCESSOR, UINT, D3D11_1DDI_VIDEO_FRAME_FORMAT)
{
}

static void APIENTRY
SetStreamColorSpace1(D3D10DDI_HDEVICE, D3D11_1DDI_HVIDEOPROCESSOR hProcessor, UINT Index,
                     D3DDDI_COLOR_SPACE_TYPE ColorSpace)
{
   if (VideoStream *stream = CastVideoStream(hProcessor, Index))
      stream->space.explicit_space = TranslateSpace(ColorSpace, &stream->space.space) != 0;
}

static void APIENTRY
SetStreamColorSpace(D3D10DDI_HDEVICE, D3D11_1DDI_HVIDEOPROCESSOR hProcessor, UINT Index,
                    const D3D11_1DDI_VIDEO_PROCESSOR_COLOR_SPACE *pColorSpace)
{
   if (VideoStream *stream = CastVideoStream(hProcessor, Index)) {
      stream->space.explicit_space = false;
      stream->space.loose = *pColorSpace;
   }
}

static void APIENTRY
SetStreamOutputRate(D3D10DDI_HDEVICE, D3D11_1DDI_HVIDEOPROCESSOR, UINT, D3D11_1DDI_VIDEO_PROCESSOR_OUTPUT_RATE, BOOL,
                    const DXGI_RATIONAL *)
{
}

static void APIENTRY
SetStreamSourceRect(D3D10DDI_HDEVICE, D3D11_1DDI_HVIDEOPROCESSOR hProcessor, UINT Index, BOOL Enable, const RECT *pRect)
{
   if (VideoStream *stream = CastVideoStream(hProcessor, Index)) {
      stream->source_enable = Enable;
      if (Enable)
         stream->source = *pRect;
   }
}

static void APIENTRY
SetStreamDestRect(D3D10DDI_HDEVICE, D3D11_1DDI_HVIDEOPROCESSOR hProcessor, UINT Index, BOOL Enable, const RECT *pRect)
{
   if (VideoStream *stream = CastVideoStream(hProcessor, Index)) {
      stream->dest_enable = Enable;
      if (Enable)
         stream->dest = *pRect;
   }
}

static void APIENTRY
SetStreamAlpha(D3D10DDI_HDEVICE, D3D11_1DDI_HVIDEOPROCESSOR hProcessor, UINT Index, BOOL Enable, FLOAT Alpha)
{
   if (VideoStream *stream = CastVideoStream(hProcessor, Index)) {
      stream->alpha_enable = Enable;
      stream->alpha = Alpha;
   }
}

static void APIENTRY
SetStreamPalette(D3D10DDI_HDEVICE, D3D11_1DDI_HVIDEOPROCESSOR, UINT, UINT, const UINT *)
{
}

static void APIENTRY
SetStreamPixelAspectRatio(D3D10DDI_HDEVICE, D3D11_1DDI_HVIDEOPROCESSOR, UINT, BOOL, const DXGI_RATIONAL *,
                          const DXGI_RATIONAL *)
{
}

static void APIENTRY
SetStreamLumaKey(D3D10DDI_HDEVICE, D3D11_1DDI_HVIDEOPROCESSOR, UINT, BOOL, FLOAT, FLOAT)
{
}

static void APIENTRY
SetStreamStereoFormat(D3D10DDI_HDEVICE, D3D11_1DDI_HVIDEOPROCESSOR, UINT, BOOL, D3D11_1DDI_VIDEO_PROCESSOR_STEREO_FORMAT,
                      BOOL, BOOL, D3D11_1DDI_VIDEO_PROCESSOR_STEREO_FLIP_MODE, int)
{
}

static void APIENTRY
SetStreamAutoProcessingMode(D3D10DDI_HDEVICE, D3D11_1DDI_HVIDEOPROCESSOR, UINT, BOOL)
{
}

static void APIENTRY
SetStreamFilter(D3D10DDI_HDEVICE, D3D11_1DDI_HVIDEOPROCESSOR, UINT, D3D11_1DDI_VIDEO_PROCESSOR_FILTER, BOOL, int)
{
}

static void APIENTRY
SetStreamRotation(D3D10DDI_HDEVICE, D3D11_1DDI_HVIDEOPROCESSOR hProcessor, UINT Index, BOOL Enable,
                  D3D11_1DDI_VIDEO_PROCESSOR_ROTATION Rotation)
{
   if (VideoStream *stream = CastVideoStream(hProcessor, Index)) {
      stream->rotation_enable = Enable;
      stream->rotation = Rotation;
   }
}

static void APIENTRY
SetStreamMirror(D3D10DDI_HDEVICE, D3D11_1DDI_HVIDEOPROCESSOR hProcessor, UINT Index, BOOL Enable, BOOL FlipHorizontal,
                BOOL FlipVertical)
{
   if (VideoStream *stream = CastVideoStream(hProcessor, Index)) {
      stream->mirror_enable = Enable;
      stream->mirror_x = FlipHorizontal;
      stream->mirror_y = FlipVertical;
   }
}

static HRESULT
CreateView(D3D10DDI_HDEVICE hDevice, void *pView, D3D10DDI_HRESOURCE hResource, UINT MipSlice, UINT ArraySlice, UINT Support)
{
   Resource *resource = CastResource(hResource);

   if (!(VideoFormatSupport(CastDevice(hDevice), resource->Format) & Support) || resource->resource->nr_samples > 1)
      return E_INVALIDARG;
   VideoView *view = new (pView) VideoView();
   view->resource = resource;
   view->level = MipSlice;
   view->layer = ArraySlice;
   return S_OK;
}

static SIZE_T APIENTRY
CalcPrivateVideoProcessorInputViewSize(D3D10DDI_HDEVICE, const D3D11_1DDIARG_CREATEVIDEOPROCESSORINPUTVIEW *)
{
   return sizeof(VideoView);
}

static HRESULT APIENTRY
CreateVideoProcessorInputView(D3D10DDI_HDEVICE hDevice, const D3D11_1DDIARG_CREATEVIDEOPROCESSORINPUTVIEW *pCreate,
                              D3D11_1DDI_HVIDEOPROCESSORINPUTVIEW hView, D3D11_1DDI_HRTVIDEOPROCESSORINPUTVIEW)
{
   return CreateView(hDevice, hView.pDrvPrivate, pCreate->hDrvResource, pCreate->MipSlice, pCreate->FirstArraySlice,
                     D3D11_1DDI_FORMAT_SUPPORT_VIDEO_PROCESSOR_INPUT);
}

static void APIENTRY
DestroyVideoProcessorInputView(D3D10DDI_HDEVICE hDevice, D3D11_1DDI_HVIDEOPROCESSORINPUTVIEW hView)
{
   Device *pDevice = CastDevice(hDevice);
   VideoView *view = static_cast<VideoView *>(hView.pDrvPrivate);

   if (!view->planes[0])
      return;
   OrderFinish(pDevice);
   for (struct pipe_sampler_view *plane : view->planes) {
      if (plane)
         pDevice->pipe->sampler_view_release(pDevice->pipe, plane);
   }
}

static SIZE_T APIENTRY
CalcPrivateVideoProcessorOutputViewSize(D3D10DDI_HDEVICE, const D3D11_1DDIARG_CREATEVIDEOPROCESSOROUTPUTVIEW *)
{
   return sizeof(VideoView);
}

static HRESULT APIENTRY
CreateVideoProcessorOutputView(D3D10DDI_HDEVICE hDevice, const D3D11_1DDIARG_CREATEVIDEOPROCESSOROUTPUTVIEW *pCreate,
                               D3D11_1DDI_HVIDEOPROCESSOROUTPUTVIEW hView, D3D11_1DDI_HRTVIDEOPROCESSOROUTPUTVIEW)
{
   return CreateView(hDevice, hView.pDrvPrivate, pCreate->hDrvResource, pCreate->MipSlice, pCreate->FirstArraySlice,
                     D3D11_1DDI_FORMAT_SUPPORT_VIDEO_PROCESSOR_OUTPUT);
}

static void APIENTRY
DestroyVideoProcessorOutputView(D3D10DDI_HDEVICE, D3D11_1DDI_HVIDEOPROCESSOROUTPUTVIEW)
{
}

static void APIENTRY
SetOutputShaderUsage(D3D10DDI_HDEVICE, D3D11_1DDI_HVIDEOPROCESSOR, BOOL)
{
}

template<class Functions>
static void
FillVideoFunctions(Functions *functions)
{
   memset(functions, 0, sizeof *functions);
   functions->pfnCalcPrivateVideoProcessorEnumSize = CalcPrivateVideoProcessorEnumSize;
   functions->pfnCreateVideoProcessorEnum = CreateVideoProcessorEnum;
   functions->pfnDestroyVideoProcessorEnum = DestroyVideoProcessorEnum;
   functions->pfnCheckVideoProcessorFormat = CheckVideoProcessorFormat;
   functions->pfnGetVideoProcessorCaps = GetVideoProcessorCaps;
   functions->pfnGetVideoProcessorRateConversionCaps = GetVideoProcessorRateConversionCaps;
   functions->pfnGetVideoProcessorCustomRate = GetVideoProcessorCustomRate;
   functions->pfnGetVideoProcessorFilterRange = GetVideoProcessorFilterRange;
   functions->pfnCalcPrivateVideoProcessorSize = CalcPrivateVideoProcessorSize;
   functions->pfnCreateVideoProcessor = CreateVideoProcessor;
   functions->pfnDestroyVideoProcessor = DestroyVideoProcessor;
   functions->pfnVideoProcessorSetOutputTargetRect = SetOutputTargetRect;
   functions->pfnVideoProcessorSetOutputBackgroundColor = SetOutputBackgroundColor;
   functions->pfnVideoProcessorSetOutputColorSpace = SetOutputColorSpace;
   functions->pfnVideoProcessorSetOutputAlphaFillMode = SetOutputAlphaFillMode;
   functions->pfnVideoProcessorSetOutputConstriction = SetOutputConstriction;
   functions->pfnVideoProcessorSetOutputStereoMode = SetOutputStereoMode;
   functions->pfnVideoProcessorSetStreamFrameFormat = SetStreamFrameFormat;
   functions->pfnVideoProcessorSetStreamColorSpace = SetStreamColorSpace;
   functions->pfnVideoProcessorSetStreamOutputRate = SetStreamOutputRate;
   functions->pfnVideoProcessorSetStreamSourceRect = SetStreamSourceRect;
   functions->pfnVideoProcessorSetStreamDestRect = SetStreamDestRect;
   functions->pfnVideoProcessorSetStreamAlpha = SetStreamAlpha;
   functions->pfnVideoProcessorSetStreamPalette = SetStreamPalette;
   functions->pfnVideoProcessorSetStreamPixelAspectRatio = SetStreamPixelAspectRatio;
   functions->pfnVideoProcessorSetStreamLumaKey = SetStreamLumaKey;
   functions->pfnVideoProcessorSetStreamStereoFormat = SetStreamStereoFormat;
   functions->pfnVideoProcessorSetStreamAutoProcessingMode = SetStreamAutoProcessingMode;
   functions->pfnVideoProcessorSetStreamFilter = SetStreamFilter;
   functions->pfnVideoProcessorSetStreamRotation = SetStreamRotation;
   functions->pfnVideoProcessorBlt = VideoProcessorBlt;
   functions->pfnCalcPrivateVideoProcessorInputViewSize = CalcPrivateVideoProcessorInputViewSize;
   functions->pfnCreateVideoProcessorInputView = CreateVideoProcessorInputView;
   functions->pfnDestroyVideoProcessorInputView = DestroyVideoProcessorInputView;
   functions->pfnCalcPrivateVideoProcessorOutputViewSize = CalcPrivateVideoProcessorOutputViewSize;
   functions->pfnCreateVideoProcessorOutputView = CreateVideoProcessorOutputView;
   functions->pfnDestroyVideoProcessorOutputView = DestroyVideoProcessorOutputView;
}

HRESULT APIENTRY
RetrieveSubObject(D3D10DDI_HDEVICE hDevice, UINT SubDeviceID, SIZE_T ParamSize, void *pParams, SIZE_T, void *)
{
   LOG_ENTRYPOINT();

   if (!VideoSupported(CastDevice(hDevice)))
      return E_NOTIMPL;
   if (SubDeviceID == D3D11_1DDI_VIDEO_FUNCTIONS && ParamSize >= sizeof(D3D11_1DDI_VIDEO_INPUT)) {
      FillVideoFunctions(static_cast<D3D11_1DDI_VIDEO_INPUT *>(pParams)->p11VideoDeviceFuncs);
      FillVideoDecoderFunctions(static_cast<D3D11_1DDI_VIDEO_INPUT *>(pParams)->p11VideoDeviceFuncs);
      return S_OK;
   }
   if (SubDeviceID == D3DWDDM2_0DDI_VIDEO_FUNCTIONS && ParamSize >= sizeof(D3DWDDM2_0DDI_VIDEO_INPUT)) {
      D3DWDDM2_0DDI_VIDEODEVICEFUNCS *functions =
         static_cast<D3DWDDM2_0DDI_VIDEO_INPUT *>(pParams)->pWDDM2_0VideoDeviceFuncs;

      FillVideoFunctions(functions);
      FillVideoDecoderFunctions(functions);
      functions->pfnCheckVideoProcessorFormatConversion = CheckVideoProcessorFormatConversion;
      functions->pfnVideoProcessorSetOutputColorSpace1 = SetOutputColorSpace1;
      functions->pfnVideoProcessorSetOutputShaderUsage = SetOutputShaderUsage;
      functions->pfnVideoProcessorSetStreamColorSpace1 = SetStreamColorSpace1;
      functions->pfnVideoProcessorSetStreamMirror = SetStreamMirror;
      return S_OK;
   }
   return E_NOTIMPL;
}
