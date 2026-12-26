/*
 * Copyright 2026 LiberNT
 * SPDX-License-Identifier: MIT
 */

/*
 * Video.h --
 *    The video processor of Direct3D 11: converts, scales and blends pictures.
 */

#ifndef VIDEO_H
#define VIDEO_H

#include "DriverIncludes.h"

struct Device;

HRESULT APIENTRY
RetrieveSubObject(D3D10DDI_HDEVICE hDevice, UINT SubDeviceID, SIZE_T ParamSize, void *pParams,
                  SIZE_T OutputParamSize, void *pOutputParamsBuffer);

UINT
VideoFormatSupport(const Device *pDevice, DXGI_FORMAT Format);

void
DestroyVideoState(Device *pDevice);

#endif /* VIDEO_H */
