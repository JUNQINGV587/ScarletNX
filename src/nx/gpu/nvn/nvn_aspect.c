/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the ScarletNX contributors */
/* aspect_y: the y scale of a perspective projection (nvn_aspect.h)

   A game builds its projection for the screen it was made for, 16:9 on the Switch, and a port whose viewport is
   16:10 draws that picture stretched: the same clip-space y covers 800 rows where the projection stretched it over
   720. The projection's y focal term, the diagonal entry m[1][1] (m[5] read as 16 floats), scaled by 720/800 takes the
   stretch back, and the 3D picture keeps its shape.

   The constants reach the GPU as bytes the game uploads (nvnCommandBufferUpdateUniformBuffer, or a root table's
   words), and nothing in them says which are a projection: they are found by their shape. A 4x4 projection has its
   right column empty (m[3], m[7], m[15] are 0), its bottom row empty but the perspective divide (m[12], m[13] are 0,
   and the divide's z is in the w row's z, m[11], or — a projection stored the other way round — in the z column's z,
   m[14]: -1 or 1 for an infinite far plane, m[11] a distance when the engine translates z, m[14] 1), two positive
   focal terms m[0] and m[5] whose ratio is the aspect (1/aspect with OpenGL's or Direct3D's maths, aspect with a
   matrix stored the other way round) and no x or y in the z row. A model, view or combined matrix fails the empty
   column or the divide, an orthographic one the focal terms' aspect, and anything that isn't a matrix at a 16-byte
   step fails the empty column.

   One upload may carry the same projection more than once, one copy per shader that reads the buffer (a game's
   constants are not always uploaded per pass): every copy in it is scaled, each where it lies, once */
#include "nx/gpu/nvn/nvn_aspect.h"
#include <stdlib.h>
#include "nx/gpu/gpu.h"
#include "nx/runtime/platform/log.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

/* a projection's zeros: exact for the entries a projection leaves 0, and loose enough for one written from single
   precision arithmetic */
#define ASPECT_Y_ZERO 1e-4f
/* its aspect's window: 16:9 is 1.7778 and 16:10 1.6, with 15:9 and 1.85:1 between. 4:3 (1.333) and 21:9 (2.333) are
   outside, and a 16:10 projection matches as a 16:9 one does: the setting is why the user says the picture is
   stretched, so what the window must not take in is another shape entirely */
#define ASPECT_Y_MIN  1.5f
#define ASPECT_Y_MAX  2.0f
/* a camera whose projection is square: the aspect is in the view or the viewport, and an engine that draws its world
   so (Civilization VI) has m[0] and m[5] equal. Only asked for by aspect_y_square, since a square matrix is not
   otherwise the shape of a screen's projection */
#define ASPECT_Y_SQUARE_MIN 0.9f
#define ASPECT_Y_SQUARE_MAX 1.1f

/* whether a projection of the aspect found is the camera's: 16:9's own window always, and a square one when the game
   keeps its aspect elsewhere (square) */
static int aspect_wanted(float aspect, int square) {
    if (aspect > ASPECT_Y_MIN && aspect < ASPECT_Y_MAX) return 1;
    return square && aspect > ASPECT_Y_SQUARE_MIN && aspect < ASPECT_Y_SQUARE_MAX;
}

/* whether m is a 4x4 perspective's sixteen floats, and its implied aspect (>= 1) in aspect */
static int projection(const float* m, float* aspect) {
    float r;
    int i;
    /* every entry finite: a NaN or an infinity anywhere is a stale or half-written buffer, not a projection (and a
       NaN fails both halves of this test) */
    for (i = 0; i < 16; i++)
        if (!(m[i] > -1e30f && m[i] < 1e30f)) return 0;
    /* each test written as the pass it is and then negated, so a NaN in any of them is not a projection */
    if (!(fabsf(m[3]) <= ASPECT_Y_ZERO) || !(fabsf(m[7]) <= ASPECT_Y_ZERO) || !(fabsf(m[15]) <= ASPECT_Y_ZERO))
        return 0;
    if (!(fabsf(m[12]) <= ASPECT_Y_ZERO) || !(fabsf(m[13]) <= ASPECT_Y_ZERO)) return 0;
    /* x and y leave z alone, and the divide comes from z: a projection stores it in one of two ways, the w row's z
       (m[11] -1 right-handed, 1 left-handed, or a distance such as 10 with z translated into w) or, stored the other
       way round, the z column. Either way one of the two is there and the row it belongs to is not a model's */
    if (!(fabsf(m[8]) <= ASPECT_Y_ZERO) || !(fabsf(m[9]) <= ASPECT_Y_ZERO)) return 0;
    if (!(fabsf(m[11]) > 1e-3f) && !(fabsf(m[14]) > 1e-3f)) return 0;
    if (!(m[0] > 0.1f) || !(m[5] > 0.1f)) return 0;  /* the focal terms, positive (a NaN is not) */
    r = m[0] / m[5];
    *aspect = r >= 1.f ? r : 1.f / r;
    return 1;
}

/* whether m is a 4x4 that maps screen pixels to clip space, its y focal negative, and its implied aspect in aspect.
   An engine drawing its world in pixels carries one: x' = 2x with the screen's width W in the w row (m[15] W, m[12]
   -W, m[13] W) and y' = -2W/H y, so m[5] is -2*W/H and m[5]/m[0] is the screen's aspect where a camera's is 1/aspect.
   It is what a viewport taller than the projection stretches just as a camera's is, and an orthographic interface
   matrix has no divide at all, so it is not one */
static int screen_projection(const float* m, float* aspect) {
    float r, w;
    int i;
    for (i = 0; i < 16; i++)
        if (!(m[i] > -1e30f && m[i] < 1e30f)) return 0;
    if (!(fabsf(m[0]) > 1e-3f) || !(m[5] < 0.f)) return 0;
    if (!(fabsf(m[1]) <= ASPECT_Y_ZERO) || !(fabsf(m[2]) <= ASPECT_Y_ZERO) || !(fabsf(m[3]) <= ASPECT_Y_ZERO)) return 0;
    if (!(fabsf(m[4]) <= ASPECT_Y_ZERO) || !(fabsf(m[6]) <= ASPECT_Y_ZERO) || !(fabsf(m[7]) <= ASPECT_Y_ZERO)) return 0;
    if (!(fabsf(m[8]) <= ASPECT_Y_ZERO) || !(fabsf(m[9]) <= ASPECT_Y_ZERO)) return 0;
    if (!(fabsf(fabsf(m[11]) - 1.f) <= 1e-3f)) return 0; /* the divide is w = the screen's width */
    w = fabsf(m[15]);
    if (!(w > 100.f)) return 0; /* a pixel-space matrix, not one in clip or world units */
    if (!(fabsf(m[12] + w) <= 1e-3f * w) || !(fabsf(m[13] - w) <= 1e-3f * w)) return 0;
    r = fabsf(m[5] / m[0]);
    *aspect = r;
    return 1;
}

int nvn_aspect_y_fix(void* data, size_t size, float factor, int square) {
    unsigned char* p = data;
    size_t off;
    int first = -1;
    if (!(factor > 0.f) || factor == 1.f || !p) return -1; /* 0 is off: the game's own projection, unscanned */
    for (off = 0; off + 64 <= size; off += 16) {
        float m[16], aspect = 0.f;
        memcpy(m, p + off, sizeof m);
        if (!projection(m, &aspect)) {
            /* a matrix drawn in screen pixels is the interface's, not the world's: scaling it squashes the HUD and
               leaves the picture stretched, so it is named and left alone */
            if (!screen_projection(m, &aspect)) continue;
            if (aspect > ASPECT_Y_MIN && aspect < ASPECT_Y_MAX)
                LOG_LIMIT(4, "aspect_y: screen projection at offset %zu, aspect %.4f (the interface's): left be\n", off,
                          aspect);
            continue;
        }
        if (!aspect_wanted(aspect, square)) {
            /* a matrix that is a projection's shape for another shape's screen: what a port whose matrix this didn't
               find needs to see, the first few only */
            LOG_LIMIT(4, "aspect_y: projection at offset %zu of %zu, aspect %.4f (not in %g..%g): left be\n", off, size,
                      aspect, ASPECT_Y_MIN, ASPECT_Y_MAX);
            continue;
        }
        {
            const float before = m[5];
            m[5] = before * factor;
            memcpy(p + off, m, sizeof m);
            LOG_LIMIT(8, "aspect_y: projection at offset %zu, m[1][1] %g -> %g (aspect %.4f, factor %g)\n", off, before,
                      m[5], aspect, factor);
        }
        if (first < 0) first = (int)off;
    }
    return first; /* the first one it changed, so a caller can tell it did */
}

int nvn_aspect_y_guest(u64 addr, unsigned size, int square) {
    unsigned off;
    if (!addr || size < 64) return 0;
    if (size > 4096) size = 4096; /* a bank's constants are not larger, and a scan is not free */
    for (off = 0; off + 64 <= size; off += 16) {
        float m[16], aspect = 0.f;
        int i;
        for (i = 0; i < 16; i++) {
            const u32 w = gmem_r32(addr + off + 4u * (u64)i);
            memcpy(&m[i], &w, sizeof m[i]);
        }
        if (!projection(m, &aspect)) continue;
        if (aspect_wanted(aspect, square)) return 1;
    }
    return 0;
}
