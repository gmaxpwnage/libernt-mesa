/*
 * Copyright 2026 LiberNT
 * SPDX-License-Identifier: MIT
 */

/*
 * VideoDecoder.cpp --
 *    The video decoder of Direct3D 11.
 *
 *    The hardware takes a whole stream and looks after its reference pictures itself. So every picture
 *    gets its headers back (see VideoHeaders.h) and goes to the hardware in the order in which the
 *    application decodes, and the result is copied to the application's texture.
 */

#include "VideoDecoder.h"

#include <new>

#include "Order.h"
#include "State.h"
#include "VideoHardware.h"
#include "VideoHeaders.h"

#include "util/u_inlines.h"
#include "util/u_math.h"

static const GUID NoEncryption =
   { 0x1b81bed0, 0xa0c7, 0x11d3, { 0xb9, 0x84, 0x00, 0xc0, 0x4f, 0x2e, 0x73, 0xc5 } };

static const struct VideoProfile
{
   GUID guid;
   enum video_codec codec;
   UINT raw; /* The value of ConfigBitstreamRaw for slices that the driver parses */
   UINT picture_size;
   UINT matrix_size;
} profiles[] = {
   /* H264_VLD_NOFGT */
   { { 0x1b81be68, 0xa0c7, 0x11d3, { 0xb9, 0x84, 0x00, 0xc0, 0x4f, 0x2e, 0x73, 0xc5 } },
     VIDEO_CODEC_H264, 2, sizeof(DXVA_PicParams_H264), sizeof(DXVA_Qmatrix_H264) },
   /* HEVC_VLD_MAIN. TODO: HEVC_VLD_MAIN10, which needs textures with P010 */
   { { 0x5b11d51b, 0x2f4c, 0x4452, { 0xbc, 0xc3, 0x09, 0xf2, 0xa1, 0x16, 0x0c, 0xc0 } },
     VIDEO_CODEC_HEVC, 1, sizeof(DXVA_PicParams_HEVC), sizeof(DXVA_Qmatrix_HEVC) },
   /* VP9_VLD_PROFILE0 */
   { { 0x463707f8, 0xa1d0, 0x4585, { 0x87, 0x6d, 0x83, 0xaa, 0x6d, 0x60, 0xb8, 0x9e } },
     VIDEO_CODEC_VP9, 1, sizeof(DXVA_PicParams_VP9), 0 },
};

/* The short form is the same for all codecs. */
typedef DXVA_Slice_H264_Short SliceControl;
static_assert(sizeof(SliceControl) == sizeof(DXVA_Slice_HEVC_Short) && sizeof(SliceControl) == sizeof(DXVA_Slice_VPx_Short),
              "slice control");

#define MAX_SLICES 1024
/* What the hardware decodes, including the copies of the picture */
#define PIXELS_PER_SECOND 160000000
/* Of the input, for headers, and for slices that grow */
#define HEADER_ROOM 0x10000

struct VideoTarget
{
   struct pipe_resource *planes[2];
   unsigned level;
   unsigned layer;
};

struct VideoDecoder
{
   const VideoProfile *profile;
   unsigned width, height;
   struct video_hardware *hardware;
   struct video_layout layout;
   uint8_t *picture;
   struct video_weaver *weaver;

   VideoTarget target;
   bool has_picture, has_matrix;
   union {
      DXVA_PicParams_H264 h264;
      DXVA_PicParams_HEVC hevc;
      DXVA_PicParams_VP9 vp9;
   } parameters;
   union {
      DXVA_Qmatrix_H264 h264;
      DXVA_Qmatrix_HEVC hevc;
   } matrix;

   /* The coded picture so far */
   uint8_t *input;
   size_t input_used;
   /* The input has the first field of a frame, and waits for the second one. */
   bool field;
   DXVA_PicEntry_H264 field_picture;
   USHORT field_number;

   /* The headers that the hardware has */
   uint8_t sequence[256];
   size_t sequence_size;
   uint8_t headers[VIDEO_HEADERS_SIZE];
   size_t headers_size;
};

struct DecoderView
{
   Resource *resource;
   unsigned level;
   unsigned layer;
};

static inline VideoDecoder *
CastDecoder(D3D11_1DDI_HDECODE hDecoder)
{
   return static_cast<VideoDecoder *>(hDecoder.pDrvPrivate);
}

static const VideoProfile *
FindProfile(const GUID *pGuid)
{
   for (const VideoProfile &profile : profiles) {
      if (!memcmp(&profile.guid, pGuid, sizeof *pGuid))
         return &profile;
   }
   return NULL;
}

/* As many bytes as a picture without compression */
static UINT
BitstreamSize(const D3D11_1DDI_VIDEO_DECODER_DESC *pDesc)
{
   return MAX2(align(pDesc->SampleWidth, 32) * align(pDesc->SampleHeight, 32) * 3 / 2, 0x100000) - HEADER_ROOM;
}

static bool
DescSupported(const D3D11_1DDI_VIDEO_DECODER_DESC *pDesc)
{
   const VideoProfile *profile = FindProfile(&pDesc->Guid);
   struct video_limits limits;

   return profile && pDesc->OutputFormat == DXGI_FORMAT_NV12 && pDesc->SampleWidth && pDesc->SampleHeight &&
          video_hardware_limits(profile->codec, &limits) && pDesc->SampleWidth <= limits.max_width &&
          pDesc->SampleHeight <= limits.max_height;
}

bool
VideoDecoderOutput(DXGI_FORMAT Format)
{
   struct video_limits limits;

   return Format == DXGI_FORMAT_NV12 && video_hardware_limits(VIDEO_CODEC_H264, &limits);
}

static const VideoProfile *
ProfileAt(UINT Index)
{
   struct video_limits limits;

   for (const VideoProfile &profile : profiles) {
      if (video_hardware_limits(profile.codec, &limits) && !Index--)
         return &profile;
   }
   return NULL;
}

static void APIENTRY
GetVideoDecoderProfileCount(D3D10DDI_HDEVICE, UINT *pCount)
{
   for (*pCount = 0; ProfileAt(*pCount); ++*pCount)
      ;
}

static void APIENTRY
GetVideoDecoderProfile(D3D10DDI_HDEVICE hDevice, UINT Index, GUID *pGuid)
{
   const VideoProfile *profile = ProfileAt(Index);

   if (profile)
      *pGuid = profile->guid;
   else
      SetError(hDevice, E_INVALIDARG);
}

static void APIENTRY
CheckVideoDecoderFormat(D3D10DDI_HDEVICE, const GUID *pGuid, DXGI_FORMAT Format, BOOL *pSupported)
{
   const VideoProfile *profile = FindProfile(pGuid);
   struct video_limits limits;

   *pSupported = profile && Format == DXGI_FORMAT_NV12 && video_hardware_limits(profile->codec, &limits);
}

static void APIENTRY
GetVideoDecoderConfigCount(D3D10DDI_HDEVICE, const D3D11_1DDI_VIDEO_DECODER_DESC *pDesc, UINT *pCount)
{
   *pCount = DescSupported(pDesc) ? 1 : 0;
}

static void APIENTRY
GetVideoDecoderConfig(D3D10DDI_HDEVICE hDevice, const D3D11_1DDI_VIDEO_DECODER_DESC *pDesc, UINT Index,
                      D3D11_1DDI_VIDEO_DECODER_CONFIG *pConfig)
{
   const VideoProfile *profile = FindProfile(&pDesc->Guid);

   if (!profile || Index) {
      SetError(hDevice, E_INVALIDARG);
      return;
   }
   memset(pConfig, 0, sizeof *pConfig);
   pConfig->guidConfigBitstreamEncryption = NoEncryption;
   pConfig->guidConfigMBcontrolEncryption = NoEncryption;
   pConfig->guidConfigResidDiffEncryption = NoEncryption;
   pConfig->ConfigBitstreamRaw = profile->raw;
   pConfig->ConfigMinRenderTargetBuffCount = 1;
}

static void APIENTRY
GetVideoDecoderBufferTypeCount(D3D10DDI_HDEVICE, const D3D11_1DDI_VIDEO_DECODER_DESC *pDesc, UINT *pCount)
{
   const VideoProfile *profile = FindProfile(&pDesc->Guid);

   *pCount = !profile ? 0 : profile->matrix_size ? 4 : 3;
}

static void APIENTRY
GetVideoDecoderBufferInfo(D3D10DDI_HDEVICE hDevice, const D3D11_1DDI_VIDEO_DECODER_DESC *pDesc, UINT Index,
                          D3D11_1DDI_VIDEO_DECODER_BUFFER_INFO *pInfo)
{
   const VideoProfile *profile = FindProfile(&pDesc->Guid);

   if (!profile) {
      SetError(hDevice, E_INVALIDARG);
      return;
   }
   switch (Index) {
   case 0:
      pInfo->Type = D3D11_1DDI_VIDEO_DECODER_BUFFER_PICTURE_PARAMETERS;
      pInfo->Size = profile->picture_size;
      break;
   case 1:
      pInfo->Type = D3D11_1DDI_VIDEO_DECODER_BUFFER_SLICE_CONTROL;
      pInfo->Size = MAX_SLICES * sizeof(SliceControl);
      break;
   case 2:
      pInfo->Type = D3D11_1DDI_VIDEO_DECODER_BUFFER_BITSTREAM;
      pInfo->Size = BitstreamSize(pDesc);
      break;
   case 3:
      if (profile->matrix_size) {
         pInfo->Type = D3D11_1DDI_VIDEO_DECODER_BUFFER_INVERSE_QUANTIZATION_MATRIX;
         pInfo->Size = profile->matrix_size;
         break;
      }
      FALLTHROUGH;
   default:
      SetError(hDevice, E_INVALIDARG);
      return;
   }
   pInfo->Usage = D3D10_DDI_USAGE_DYNAMIC;
}

static void
SetTarget(VideoDecoder *decoder, const DecoderView *view)
{
   VideoTarget *target = &decoder->target;

   pipe_resource_reference(&target->planes[0], view ? view->resource->resource : NULL);
   pipe_resource_reference(&target->planes[1], view ? view->resource->chroma : NULL);
   target->level = view ? view->level : 0;
   target->layer = view ? view->layer : 0;
}

static void
CloseHardware(VideoDecoder *decoder)
{
   if (decoder->hardware)
      video_hardware_close(decoder->hardware);
   decoder->hardware = NULL;
   decoder->sequence_size = decoder->headers_size = 0;
   decoder->input_used = 0;
   decoder->field = false;
   if (decoder->weaver)
      video_weaver_destroy(decoder->weaver);
   decoder->weaver = NULL;
   os_free_aligned(decoder->picture);
   decoder->picture = NULL;
   free(decoder->input);
   decoder->input = NULL;
}

static HRESULT
OpenHardware(VideoDecoder *decoder, unsigned width, unsigned height)
{
   CloseHardware(decoder);
   decoder->hardware = video_hardware_open(decoder->profile->codec, width, height, &decoder->layout);
   if (!decoder->hardware)
      return E_FAIL;
   assert(decoder->layout.chroma_offset >= decoder->layout.pitch * height);
   decoder->width = width;
   decoder->height = height;
   decoder->input = (uint8_t *)malloc(decoder->layout.input_bytes);
   decoder->picture = (uint8_t *)os_malloc_aligned(
      MAX2(decoder->layout.picture_bytes, 2 * (size_t)decoder->layout.field_bytes), 4096);
   if (decoder->input && decoder->picture)
      return S_OK;
   CloseHardware(decoder);
   return E_OUTOFMEMORY;
}

static SIZE_T APIENTRY
CalcPrivateVideoDecoderSize(D3D10DDI_HDEVICE, const D3D11_1DDIARG_CREATEVIDEODECODER *)
{
   return sizeof(VideoDecoder);
}

static HRESULT APIENTRY
CreateVideoDecoder(D3D10DDI_HDEVICE, const D3D11_1DDIARG_CREATEVIDEODECODER *pCreate, D3D11_1DDI_HDECODE hDecoder,
                   D3D11_1DDI_HRTDECODE)
{
   LOG_ENTRYPOINT();

   const VideoProfile *profile = FindProfile(&pCreate->Desc.Guid);
   const unsigned unit = profile && profile->codec == VIDEO_CODEC_H264 ? 16 : profile && profile->codec == VIDEO_CODEC_HEVC ? 8 : 1;

   if (!DescSupported(&pCreate->Desc) || pCreate->Config.ConfigBitstreamRaw != profile->raw)
      return E_INVALIDARG;
   VideoDecoder *decoder = new (hDecoder.pDrvPrivate) VideoDecoder();
   decoder->profile = profile;
   /* The size in the headers of the stream is a multiple of its blocks. */
   return OpenHardware(decoder, align(pCreate->Desc.SampleWidth, unit), align(pCreate->Desc.SampleHeight, unit));
}

static void APIENTRY
DestroyVideoDecoder(D3D10DDI_HDEVICE hDevice, D3D11_1DDI_HDECODE hDecoder)
{
   VideoDecoder *decoder = CastDecoder(hDecoder);

   OrderFinish(CastDevice(hDevice));
   SetTarget(decoder, NULL);
   CloseHardware(decoder);
}

static void
WritePicture(Device *pDevice, VideoDecoder *decoder, const uint8_t *picture)
{
   struct pipe_context *pipe = pDevice->pipe;
   const VideoTarget *target = &decoder->target;

   assert(target->planes[0] && target->planes[1]);
   for (unsigned i = 0; i < 2; i++) {
      struct pipe_resource *plane = target->planes[i];
      const unsigned width = MIN2(u_minify(plane->width0, target->level), DIV_ROUND_UP(decoder->width, 1u << i));
      const unsigned height = MIN2(u_minify(plane->height0, target->level), DIV_ROUND_UP(decoder->height, 1u << i));
      const bool whole = !plane->last_level && plane->array_size <= 1;
      struct pipe_box box;

      u_box_2d_zslice(0, 0, target->layer, width, height, &box);
      pipe->texture_subdata(pipe, plane, target->level,
                            PIPE_MAP_WRITE | (whole ? PIPE_MAP_DISCARD_WHOLE_RESOURCE : PIPE_MAP_DISCARD_RANGE), &box,
                            picture + (i ? decoder->layout.chroma_offset : 0), decoder->layout.pitch, 0);
   }
}

static HRESULT
DecodeInput(Device *pDevice, VideoDecoder *decoder)
{
   const size_t bytes = decoder->input_used;

   decoder->input_used = 0;
   decoder->field = false;
   if (!bytes)
      return S_OK;
   switch (video_hardware_decode(decoder->hardware, &decoder->layout, decoder->input, bytes, decoder->picture)) {
   case VIDEO_DECODED:
      WritePicture(pDevice, decoder, decoder->picture);
      return S_OK;
   case VIDEO_DECODED_FIELDS: {
      const void *picture = NULL;

      if (!decoder->weaver)
         decoder->weaver = video_weaver_create(pDevice->pipe, &decoder->layout, decoder->width, decoder->height,
                                               decoder->picture);
      if (decoder->weaver)
         picture = video_weaver_run(decoder->weaver, pDevice->pipe);
      if (!picture)
         return E_FAIL;
      WritePicture(pDevice, decoder, static_cast<const uint8_t *>(picture));
      return S_OK;
   }
   case VIDEO_NO_PICTURE:
      /* The headers may be lost as well. */
      decoder->sequence_size = decoder->headers_size = 0;
      return S_OK;
   default:
      /* The next picture that needs no others starts anew. */
      CloseHardware(decoder);
      return E_FAIL;
   }
}

static HRESULT APIENTRY
VideoDecoderBeginFrame(D3D10DDI_HDEVICE hDevice, D3D11_1DDI_HDECODE hDecoder,
                       const D3D11_1DDIARG_VIDEODECODERBEGINFRAME *pBegin)
{
   VideoDecoder *decoder = CastDecoder(hDecoder);
   const DecoderView *view = static_cast<const DecoderView *>(pBegin->hOutputView.pDrvPrivate);

   OrderFinish(CastDevice(hDevice));
   /* A field whose other one goes elsewhere stays alone */
   if (decoder->field &&
       (decoder->target.planes[0] != view->resource->resource || decoder->target.layer != view->layer))
      DecodeInput(CastDevice(hDevice), decoder);
   SetTarget(decoder, view);
   decoder->has_picture = decoder->has_matrix = false;
   return S_OK;
}

static bool
AppendInput(VideoDecoder *decoder, const void *data, size_t bytes)
{
   if (bytes > decoder->layout.input_bytes - decoder->input_used)
      return false;
   memcpy(decoder->input + decoder->input_used, data, bytes);
   decoder->input_used += bytes;
   return true;
}

/* The size that the headers of this picture will have */
static bool
CodedSize(const VideoDecoder *decoder, unsigned *width, unsigned *height)
{
   switch (decoder->profile->codec) {
   case VIDEO_CODEC_H264: {
      const DXVA_PicParams_H264 *picture = &decoder->parameters.h264;
      if (!H264Describable(picture))
         return false;
      *width = (picture->wFrameWidthInMbsMinus1 + 1) * 16;
      *height = (picture->wFrameHeightInMbsMinus1 + 1) * 16;
      return true;
   }
   case VIDEO_CODEC_HEVC: {
      const DXVA_PicParams_HEVC *picture = &decoder->parameters.hevc;
      if (!HevcDescribable(picture) || picture->bit_depth_luma_minus8)
         return false;
      *width = picture->PicWidthInMinCbsY * (8 << picture->log2_min_luma_coding_block_size_minus3);
      *height = picture->PicHeightInMinCbsY * (8 << picture->log2_min_luma_coding_block_size_minus3);
      return true;
   }
   default: {
      const DXVA_PicParams_VP9 *picture = &decoder->parameters.vp9;
      if (picture->profile || picture->BitDepthMinus8Luma || !picture->width || !picture->height)
         return false;
      *width = picture->width;
      *height = picture->height;
      return true;
   }
   }
}

/* Is this picture decoded without others? */
static bool
StartsStream(const VideoDecoder *decoder)
{
   switch (decoder->profile->codec) {
   case VIDEO_CODEC_H264:
      return decoder->parameters.h264.IntraPicFlag;
   case VIDEO_CODEC_HEVC:
      return decoder->parameters.hevc.IrapPicFlag;
   default:
      return !decoder->parameters.vp9.frame_type;
   }
}

static HRESULT
StartPicture(Device *pDevice, VideoDecoder *decoder)
{
   unsigned width, height;

   if (!CodedSize(decoder, &width, &height))
      return E_INVALIDARG;
   if (decoder->field) {
      const DXVA_PicParams_H264 *picture = &decoder->parameters.h264;
      const bool second = picture->field_pic_flag && picture->frame_num == decoder->field_number &&
                          picture->CurrPic.Index7Bits == decoder->field_picture.Index7Bits &&
                          picture->CurrPic.AssociatedFlag != decoder->field_picture.AssociatedFlag;
      if (!second) {
         const HRESULT hr = DecodeInput(pDevice, decoder);
         if (FAILED(hr))
            return hr;
      }
   }
   if (!decoder->hardware || width != decoder->width || height != decoder->height) {
      if (!StartsStream(decoder))
         return E_FAIL;
      return OpenHardware(decoder, width, height);
   }
   return S_OK;
}

static bool
AppendHeaders(VideoDecoder *decoder, int id)
{
   const bool hevc = decoder->profile->codec == VIDEO_CODEC_HEVC;
   uint8_t header[VIDEO_HEADERS_SIZE];
   size_t bytes;

   if (id < 0)
      return false;
   bytes = hevc ? HevcSequenceHeader(&decoder->parameters.hevc, header, sizeof decoder->sequence)
                : H264SequenceHeader(&decoder->parameters.h264, header, sizeof decoder->sequence);
   if (!bytes)
      return false;
   if (bytes != decoder->sequence_size || memcmp(header, decoder->sequence, bytes)) {
      if (!AppendInput(decoder, header, bytes))
         return false;
      memcpy(decoder->sequence, header, bytes);
      decoder->sequence_size = bytes;
      decoder->headers_size = 0;
   }
   bytes = hevc ? HevcPictureHeader(&decoder->parameters.hevc, decoder->has_matrix ? &decoder->matrix.hevc : NULL, id,
                                    header, sizeof header)
                : H264PictureHeader(&decoder->parameters.h264, decoder->has_matrix ? &decoder->matrix.h264 : NULL, id,
                                    header, sizeof header);
   if (!bytes)
      return false;
   if (bytes != decoder->headers_size || memcmp(header, decoder->headers, bytes)) {
      if (!AppendInput(decoder, header, bytes))
         return false;
      memcpy(decoder->headers, header, bytes);
      decoder->headers_size = bytes;
   }
   return true;
}

static bool
AppendSlice(VideoDecoder *decoder, const uint8_t *data, size_t bytes, USHORT chopping)
{
   static const uint8_t start[] = { 0, 0, 1 };

   if (decoder->profile->codec == VIDEO_CODEC_VP9)
      return AppendInput(decoder, data, bytes);

   /* 0: a whole slice. 1: its start, 2: its end, 3: neither */
   if (chopping >= 2)
      return AppendInput(decoder, data, bytes);
   while (bytes > 3 && !data[0] && !data[1] && data[2] != 1) {
      data++;
      bytes--;
   }
   if (bytes > 3 && !memcmp(data, start, sizeof start)) {
      data += sizeof start;
      bytes -= sizeof start;
   }
   /* The application fills up with zeros. */
   while (!chopping && bytes && !data[bytes - 1])
      bytes--;
   if (decoder->profile->codec == VIDEO_CODEC_H264) {
      return AppendHeaders(decoder, H264SliceParameterSet(data, bytes)) && AppendInput(decoder, start, sizeof start) &&
             AppendInput(decoder, data, bytes);
   }
   if (!AppendHeaders(decoder, HevcSliceParameterSet(data, bytes)))
      return false;
   const size_t used = HevcSlice(&decoder->parameters.hevc, data, bytes, decoder->input + decoder->input_used,
                                 decoder->layout.input_bytes - decoder->input_used);
   decoder->input_used += used;
   return used != 0;
}

class MappedBuffer
{
   struct pipe_context *pipe;
   struct pipe_transfer *transfer;

public:
   const uint8_t *data;

   MappedBuffer(Device *pDevice, D3D10DDI_HRESOURCE hResource, UINT offset, UINT bytes)
      : pipe(pDevice->pipe), transfer(NULL), data(NULL)
   {
      struct pipe_resource *buffer = CastPipeBuffer(hResource);

      if (bytes && offset <= buffer->width0 && bytes <= buffer->width0 - offset) {
         /* The GPU never writes to it */
         data = (const uint8_t *)pipe_buffer_map_range(pipe, buffer, offset, bytes, PIPE_MAP_READ | PIPE_MAP_UNSYNCHRONIZED,
                                                       &transfer);
      }
   }
   ~MappedBuffer()
   {
      if (data)
         pipe_buffer_unmap(pipe, transfer);
   }
};

template<class Desc>
static const Desc *
FindBuffer(const Desc *pBuffers, UINT Count, D3D11_1DDI_VIDEO_DECODER_BUFFER_TYPE Type)
{
   for (UINT i = 0; i < Count; i++) {
      if (pBuffers[i].BufferType == Type)
         return &pBuffers[i];
   }
   return NULL;
}

template<class Desc>
static HRESULT
CopyParameters(Device *pDevice, const Desc *pBuffer, void *target, UINT bytes)
{
   if (pBuffer->DataSize < bytes)
      return E_INVALIDARG;
   MappedBuffer buffer(pDevice, pBuffer->hResource, pBuffer->DataOffset, bytes);
   if (!buffer.data)
      return E_FAIL;
   memcpy(target, buffer.data, bytes);
   return S_OK;
}

template<class Desc>
static HRESULT APIENTRY
VideoDecoderSubmitBuffers(D3D10DDI_HDEVICE hDevice, D3D11_1DDI_HDECODE hDecoder, UINT Count, const Desc *pBuffers)
{
   Device *pDevice = CastDevice(hDevice);
   VideoDecoder *decoder = CastDecoder(hDecoder);
   const VideoProfile *profile = decoder->profile;
   HRESULT hr = S_OK;

   if (!decoder->target.planes[0])
      return E_INVALIDARG;
   OrderFinish(pDevice);
   if (const Desc *matrix = FindBuffer(pBuffers, Count, D3D11_1DDI_VIDEO_DECODER_BUFFER_INVERSE_QUANTIZATION_MATRIX)) {
      if (!profile->matrix_size)
         return E_INVALIDARG;
      hr = CopyParameters(pDevice, matrix, &decoder->matrix, profile->matrix_size);
      if (FAILED(hr))
         return hr;
      decoder->has_matrix = true;
   }
   if (const Desc *picture = FindBuffer(pBuffers, Count, D3D11_1DDI_VIDEO_DECODER_BUFFER_PICTURE_PARAMETERS)) {
      hr = CopyParameters(pDevice, picture, &decoder->parameters, profile->picture_size);
      if (SUCCEEDED(hr))
         hr = StartPicture(pDevice, decoder);
      if (FAILED(hr))
         return hr;
      decoder->has_picture = true;
   }

   const Desc *control = FindBuffer(pBuffers, Count, D3D11_1DDI_VIDEO_DECODER_BUFFER_SLICE_CONTROL);
   const Desc *bitstream = FindBuffer(pBuffers, Count, D3D11_1DDI_VIDEO_DECODER_BUFFER_BITSTREAM);
   if (!control && !bitstream)
      return S_OK;
   if (!control || !bitstream || !decoder->has_picture || !decoder->hardware)
      return E_INVALIDARG;
   const UINT slices = control->DataSize / sizeof(SliceControl);
   if (!slices || slices > MAX_SLICES)
      return E_INVALIDARG;
   MappedBuffer controls(pDevice, control->hResource, control->DataOffset, slices * sizeof(SliceControl));
   MappedBuffer data(pDevice, bitstream->hResource, bitstream->DataOffset, bitstream->DataSize);
   if (!controls.data || !data.data)
      return E_FAIL;
   for (UINT i = 0; i < slices; i++) {
      SliceControl slice;

      memcpy(&slice, controls.data + i * sizeof slice, sizeof slice);
      if (slice.BSNALunitDataLocation > bitstream->DataSize ||
          slice.SliceBytesInBuffer > bitstream->DataSize - slice.BSNALunitDataLocation ||
          !AppendSlice(decoder, data.data + slice.BSNALunitDataLocation, slice.SliceBytesInBuffer, slice.wBadSliceChopping)) {
         decoder->input_used = 0;
         decoder->sequence_size = decoder->headers_size = 0;
         decoder->field = false;
         return E_INVALIDARG;
      }
   }
   return S_OK;
}

static void APIENTRY
VideoDecoderEndFrame(D3D10DDI_HDEVICE hDevice, D3D11_1DDI_HDECODE hDecoder)
{
   VideoDecoder *decoder = CastDecoder(hDecoder);
   const DXVA_PicParams_H264 *picture = &decoder->parameters.h264;

   if (!decoder->has_picture || !decoder->hardware)
      return;
   decoder->has_picture = false;
   if (decoder->profile->codec == VIDEO_CODEC_H264 && picture->field_pic_flag && !decoder->field && decoder->input_used) {
      /* The hardware makes one picture out of both fields. */
      decoder->field = true;
      decoder->field_picture = picture->CurrPic;
      decoder->field_number = picture->frame_num;
      return;
   }
   OrderFinish(CastDevice(hDevice));
   SetError(hDevice, DecodeInput(CastDevice(hDevice), decoder));
}

/* Only tells this decoder from others */
static HRESULT APIENTRY
VideoDecoderGetHandle(D3D10DDI_HDEVICE, D3D11_1DDI_HDECODE hDecoder, HANDLE *pHandle)
{
   *pHandle = hDecoder.pDrvPrivate;
   return S_OK;
}

static void APIENTRY
QueryVideoCapabilities(D3D10DDI_HDEVICE hDevice, D3DWDDM2_0DDI_VIDEO_CAPABILITY_QUERY QueryType, UINT DataSize, void *pData)
{
   switch (QueryType) {
   case D3DWDDM2_0DDI_VIDEO_CAPABILITY_QUERY_DECODER_CAPS: {
      auto *query = static_cast<D3DWDDM2_0DDI_VIDEO_CAPABILITY_DECODER_CAPS *>(pData);
      if (DataSize < sizeof *query)
         break;
      const D3D11_1DDI_VIDEO_DECODER_DESC desc =
         { query->DecodeProfile, query->SampleWidth, query->SampleHeight, DXGI_FORMAT_NV12 };
      if (query->pCryptoType || !DescSupported(&desc)) {
         query->Caps = D3DWDDM2_0DDI_VIDEO_DECODER_CAP_UNSUPPORTED;
      } else {
         const uint64_t pixels = (uint64_t)query->SampleWidth * query->SampleHeight * query->FrameRate.Numerator;
         query->Caps = pixels > (uint64_t)PIXELS_PER_SECOND * MAX2(query->FrameRate.Denominator, 1u) ?
            D3DWDDM2_0DDI_VIDEO_DECODER_CAP_NON_REAL_TIME : 0;
      }
      return;
   }
   /* Pictures only come in the size of the stream. */
   case D3DWDDM2_0DDI_VIDEO_CAPABILITY_QUERY_DECODER_DOWNSAMPLING: {
      auto *query = static_cast<D3DWDDM2_0DDI_VIDEO_CAPABILITY_DECODER_DOWNSAMPLING *>(pData);
      if (DataSize < sizeof *query)
         break;
      query->Supported = query->RealTime = FALSE;
      return;
   }
   case D3DWDDM2_0DDI_VIDEO_CAPABILITY_QUERY_DECODER_DOWNSAMPLE_OUTPUT_FORMAT: {
      auto *query = static_cast<D3DWDDM2_0DDI_VIDEO_CAPABILITY_DECODER_DOWNSAMPLE_OUTPUT_FORMAT *>(pData);
      if (DataSize < sizeof *query)
         break;
      query->Supported = FALSE;
      return;
   }
   default:
      break;
   }
   SetError(hDevice, E_INVALIDARG);
}

static SIZE_T APIENTRY
CalcPrivateVideoDecoderOutputViewSize(D3D10DDI_HDEVICE, const D3D11_1DDIARG_CREATEVIDEODECODEROUTPUTVIEW *)
{
   return sizeof(DecoderView);
}

static HRESULT APIENTRY
CreateVideoDecoderOutputView(D3D10DDI_HDEVICE, const D3D11_1DDIARG_CREATEVIDEODECODEROUTPUTVIEW *pCreate,
                             D3D11_1DDI_HVIDEODECODEROUTPUTVIEW hView, D3D11_1DDI_HRTVIDEODECODEROUTPUTVIEW)
{
   Resource *resource = CastResource(pCreate->hDrvResource);

   if (resource->Format != DXGI_FORMAT_NV12 || !resource->chroma)
      return E_INVALIDARG;
   DecoderView *view = new (hView.pDrvPrivate) DecoderView();
   view->resource = resource;
   view->level = pCreate->MipSlice;
   view->layer = pCreate->FirstArraySlice;
   return S_OK;
}

static void APIENTRY
DestroyVideoDecoderOutputView(D3D10DDI_HDEVICE, D3D11_1DDI_HVIDEODECODEROUTPUTVIEW)
{
}

template<class Functions>
static bool
FillFunctions(Functions *functions)
{
   if (!ProfileAt(0))
      return false;
   functions->pfnGetVideoDecoderProfileCount = GetVideoDecoderProfileCount;
   functions->pfnGetVideoDecoderProfile = GetVideoDecoderProfile;
   functions->pfnCheckVideoDecoderFormat = CheckVideoDecoderFormat;
   functions->pfnGetVideoDecoderConfigCount = GetVideoDecoderConfigCount;
   functions->pfnGetVideoDecoderConfig = GetVideoDecoderConfig;
   functions->pfnGetVideoDecoderBufferTypeCount = GetVideoDecoderBufferTypeCount;
   functions->pfnGetVideoDecoderBufferInfo = GetVideoDecoderBufferInfo;
   functions->pfnCalcPrivateVideoDecoderSize = CalcPrivateVideoDecoderSize;
   functions->pfnCreateVideoDecoder = CreateVideoDecoder;
   functions->pfnDestroyVideoDecoder = DestroyVideoDecoder;
   functions->pfnVideoDecoderGetHandle = VideoDecoderGetHandle;
   functions->pfnVideoDecoderBeginFrame = VideoDecoderBeginFrame;
   functions->pfnVideoDecoderEndFrame = VideoDecoderEndFrame;
   functions->pfnVideoDecoderSubmitBuffers = VideoDecoderSubmitBuffers<D3D11_1DDI_VIDEO_DECODER_BUFFER_DESC>;
   functions->pfnCalcPrivateVideoDecoderOutputViewSize = CalcPrivateVideoDecoderOutputViewSize;
   functions->pfnCreateVideoDecoderOutputView = CreateVideoDecoderOutputView;
   functions->pfnDestroyVideoDecoderOutputView = DestroyVideoDecoderOutputView;
   return true;
}

void
FillVideoDecoderFunctions(D3D11_1DDI_VIDEODEVICEFUNCS *pFunctions)
{
   FillFunctions(pFunctions);
}

void
FillVideoDecoderFunctions(D3DWDDM2_0DDI_VIDEODEVICEFUNCS *pFunctions)
{
   if (FillFunctions(pFunctions)) {
      pFunctions->pfnVideoDecoderSubmitBuffers1 = VideoDecoderSubmitBuffers<D3DWDDM2_0DDI_VIDEO_DECODER_BUFFER_DESC1>;
      pFunctions->pfnQueryVideoCapabilities = QueryVideoCapabilities;
   }
}
