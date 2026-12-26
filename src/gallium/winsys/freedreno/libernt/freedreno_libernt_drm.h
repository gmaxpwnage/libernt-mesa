/*
 * Copyright 2026 LiberNT
 * SPDX-License-Identifier: MIT
 */

#ifndef FREEDRENO_LIBERNT_DRM_H
#define FREEDRENO_LIBERNT_DRM_H

#include <stdint.h>

/* Makes a buffer of this process' cached memory from the start of a page on, 0 on failure.
 * The GPU, but not the CPU, can go on for another padding bytes, whose contents are lost.
 */
uint32_t freedreno_libernt_import_memory(void *memory, uint32_t size, uint32_t padding);

/* Calls release once the buffer is closed.  The kernel keeps its pages until the GPU is done with them. */
void freedreno_libernt_set_owner(uint32_t handle, void (*release)(void *owner), void *owner);

#endif /* FREEDRENO_LIBERNT_DRM_H */
