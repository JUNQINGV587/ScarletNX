/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the ScarletNX contributors */
/* aspect_y: the y scale of a perspective projection matrix, for a game whose viewport is another shape than the
   picture it builds its projection for (docs/user/settings.md, docs/layers/gpu/nvn.md).
   A game made for a 16:9 screen, drawn into a 16:10 viewport, has its 3D picture stretched vertically: the projection
   still says 16:9 while the viewport's pixels are 16:10, so the same clip-space y covers more rows. Scaling the
   projection's y focal term (m[1][1], the diagonal entry, which is m[5] in a matrix read as 16 floats, column- or
   row-major alike) by 720/800 takes the stretch back */
#ifndef SNX_NVN_ASPECT_H
#define SNX_NVN_ASPECT_H
#include <stddef.h>
#include <stdint.h>
#include "nx/gpu/gpu.h"

/* The perspective projection in data, size bytes of shader constants held at 16-byte steps, with m[1][1] multiplied by
   factor in place: the offset of the first matrix it changed, or -1 for none. Every copy in an upload is scaled, each
   where it lies and once, since one upload may carry the projection more than once. factor 0 (or 1, which changes
   nothing) is not scanned. Each hit logs once, for the log's first few */
int nvn_aspect_y_fix(void* data, size_t size, float factor, int square);

/* Whether the guest memory at addr, size bytes, holds a projection nvn_aspect_y_fix would scale, read through
   gmem_r32: a constant buffer whose bytes the GPU reads straight from guest memory (a bank window) has to be staged
   as a copy before it can be patched, and this is how the renderer asks before it stages one. square asks for a
   square projection (aspect_y_square) */
int nvn_aspect_y_guest(u64 addr, unsigned size, int square);

#endif
