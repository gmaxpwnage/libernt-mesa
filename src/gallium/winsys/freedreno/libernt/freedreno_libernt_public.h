/*
 * Copyright 2026 LiberNT
 * SPDX-License-Identifier: MIT
 */

#ifndef FREEDRENO_LIBERNT_PUBLIC_H
#define FREEDRENO_LIBERNT_PUBLIC_H

#include <stdbool.h>
#include <stdint.h>
#include <windows.h>

struct pipe_screen;
struct pipe_context;
struct pipe_resource;

/* Whether there is a GPU that works */
bool freedreno_libernt_open(void);

struct pipe_screen *freedreno_libernt_screen_create(void);

/* A linear image or a buffer in this process' own memory, which has to stay
 * mapped at whole pages for as long as the resource exists.  Without a stride
 * the layout is the one that resource_create_unbacked() gives the template.
 * If it succeeds, release (optional) is called when the memory can go.
 */
struct pipe_resource *freedreno_libernt_import(struct pipe_screen *screen,
                                               const struct pipe_resource *templ,
                                               void *memory, uint32_t size,
                                               uint32_t stride,
                                               void (*release)(void *owner),
                                               void *owner);

/* Freedreno keeps 32-bit depth and stencil apart: this makes one resource of
 * both and takes the reference to the stencil.
 */
void freedreno_libernt_attach_stencil(struct pipe_resource *depth,
                                      struct pipe_resource *stencil);

/* Each image takes over the memory of the next one, the last one that of the
 * first.  All of them are linear and of the same format and size.
 */
void freedreno_libernt_rotate(struct pipe_context *context,
                              struct pipe_resource *const *resources,
                              unsigned count);

void freedreno_libernt_present(struct pipe_context *context,
                               struct pipe_resource *resource, HDC hdc);

/* Flushes the context and sets the event once the GPU has done all its work. */
bool freedreno_libernt_signal(struct pipe_context *context, HANDLE event);

#endif /* FREEDRENO_LIBERNT_PUBLIC_H */
