/*
 * Copyright 2026 LiberNT
 * SPDX-License-Identifier: MIT
 */

/*
 * VideoHeaders.h --
 *    Makes a stream out of the pictures that an application sends to a decoder.
 *
 *    The application parses the stream and only passes on the slices, with the contents of the other
 *    headers in structures. Hardware that parses the stream itself needs these headers back. They need
 *    not be those of the original stream, but must lead to the same pictures.
 */

#ifndef VIDEO_HEADERS_H
#define VIDEO_HEADERS_H

#include <windows.h>
#include <dxva.h>

#include <stddef.h>
#include <stdint.h>

/* Enough for all headers of one picture */
#define VIDEO_HEADERS_SIZE 4096

/* Is the bitstream something that the structures describe completely? */
bool
H264Describable(const DXVA_PicParams_H264 *pPicture);

bool
HevcDescribable(const DXVA_PicParams_HEVC *pPicture);

/* The number of the picture parameter set that a slice refers to, or -1. The data starts with the NAL unit header. */
int
H264SliceParameterSet(const uint8_t *data, size_t size);

int
HevcSliceParameterSet(const uint8_t *data, size_t size);

/* These return the number of bytes, or 0 if they do not fit or cannot be made. All start with a start code. */
size_t
H264SequenceHeader(const DXVA_PicParams_H264 *pPicture, uint8_t *out, size_t size);

size_t
H264PictureHeader(const DXVA_PicParams_H264 *pPicture, const DXVA_Qmatrix_H264 *pMatrix, unsigned id, uint8_t *out,
                  size_t size);

size_t
HevcSequenceHeader(const DXVA_PicParams_HEVC *pPicture, uint8_t *out, size_t size);

/* The matrix is only used if the picture says so. */
size_t
HevcPictureHeader(const DXVA_PicParams_HEVC *pPicture, const DXVA_Qmatrix_HEVC *pMatrix, unsigned id, uint8_t *out,
                  size_t size);

/* A slice names its reference pictures with sets from the sequence header, which the application does not pass on.
 * This writes the slice with the set spelled out. */
size_t
HevcSlice(const DXVA_PicParams_HEVC *pPicture, const uint8_t *data, size_t data_size, uint8_t *out, size_t size);

#endif /* VIDEO_HEADERS_H */
