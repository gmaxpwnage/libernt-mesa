/*
 * Copyright 2026 LiberNT
 * SPDX-License-Identifier: MIT
 */

/*
 * VideoHardware.h --
 *    What a target provides to decode video: hardware that takes one picture of a stream after the other.
 */

#ifndef VIDEO_HARDWARE_H
#define VIDEO_HARDWARE_H

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

enum video_codec
{
   VIDEO_CODEC_H264,
   VIDEO_CODEC_HEVC,
   VIDEO_CODEC_VP9,
   VIDEO_CODEC_COUNT,
};

enum video_result
{
   VIDEO_DECODED,
   /* The picture is two compressed fields, see video_weaver_run(). */
   VIDEO_DECODED_FIELDS,
   /* The stream was too damaged for this picture. The next ones may work. */
   VIDEO_NO_PICTURE,
   VIDEO_FAILED,
};

struct video_limits
{
   unsigned max_width;
   unsigned max_height;
};

/* Pictures are NV12. */
struct video_layout
{
   unsigned pitch;
   unsigned chroma_offset;
   size_t picture_bytes;
   size_t input_bytes;
   /* Of one of the fields that interlaced pictures consist of, or 0 */
   unsigned field_bytes;
   unsigned field_chroma_offset;
};

struct video_hardware;

/* Does the hardware decode this with 8 bits per sample? */
bool
video_hardware_limits(enum video_codec codec, struct video_limits *limits);

struct video_hardware *
video_hardware_open(enum video_codec codec, unsigned width, unsigned height, struct video_layout *layout);

/* The input is one picture with its headers, in the order of the stream. The output has room for both forms. */
enum video_result
video_hardware_decode(struct video_hardware *hardware, const struct video_layout *layout, const void *input,
                      size_t input_bytes, void *picture);

void
video_hardware_close(struct video_hardware *hardware);

struct pipe_context;
struct video_weaver;

/* Makes whole pictures out of two fields, which are at whole pages and stay there as long as the weaver exists. */
struct video_weaver *
video_weaver_create(struct pipe_context *pipe, const struct video_layout *layout, unsigned width, unsigned height,
                    void *fields);

/* Returns the picture, which has the same layout as one that is not interlaced, until the next call. */
const void *
video_weaver_run(struct video_weaver *weaver, struct pipe_context *pipe);

void
video_weaver_destroy(struct video_weaver *weaver);

#ifdef __cplusplus
}
#endif

#endif /* VIDEO_HARDWARE_H */
