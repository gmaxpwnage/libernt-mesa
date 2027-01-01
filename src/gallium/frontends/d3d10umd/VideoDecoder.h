/*
 * Copyright 2026 LiberNT
 * SPDX-License-Identifier: MIT
 */

/*
 * VideoDecoder.h --
 *    The video decoder of Direct3D 11.
 */

#ifndef VIDEO_DECODER_H
#define VIDEO_DECODER_H

#include "DriverIncludes.h"

/* Leaves the functions out if there is no hardware. */
void
FillVideoDecoderFunctions(D3D11_1DDI_VIDEODEVICEFUNCS *pFunctions);

void
FillVideoDecoderFunctions(D3DWDDM2_0DDI_VIDEODEVICEFUNCS *pFunctions);

/* Can pictures of this format be decoded to? */
bool
VideoDecoderOutput(DXGI_FORMAT Format);

#endif /* VIDEO_DECODER_H */
