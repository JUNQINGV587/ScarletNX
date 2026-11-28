/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the ScarletNX contributors */
/* aspect_y (gpu/nvn/nvn_aspect.c), the y scale a port with a viewport of another shape than the game's gives its
   perspective projection, over synthetic shader constants:
   - a 4x4 perspective at a 16-byte step, with its right column and bottom row empty but the perspective divide, two
     positive focal terms m[0] and m[5] whose ratio is a 16:9 or 16:10 screen's, and a nonzero m[14], has m[5] scaled;
     the other fifteen floats are the game's, byte for byte
   - the ratio read either way round (1/aspect as OpenGL and Direct3D store it, aspect as the transposed maths does)
   - every projection in an upload: a game that uploads the same one twice (a copy per shader) gets both scaled
   - a matrix that isn't a perspective (identity, a model's affine, an orthographic, a combined view-projection whose
     m[15] is not 0) is left as it is, as is a 4:3 or 21:9 projection, and a NaN
   - factor 0 (off) and 1 change no byte and report no offset */
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "nx/gpu/nvn/nvn_aspect.h"

#define CHECK(c)                                                                                                       \
    do {                                                                                                               \
        if (!(c)) {                                                                                                    \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);                                               \
            return 1;                                                                                                  \
        }                                                                                                              \
    } while (0)

static char g_log[8192];
void logf_(int lvl, const char* fmt, ...) {
    va_list a;
    size_t n = strlen(g_log);
    (void)lvl;
    va_start(a, fmt);
    vsnprintf(g_log + n, sizeof g_log - n, fmt, a);
    va_end(a);
}

/* a projection as OpenGL's maths stores it, column-major in memory: f/aspect, f, z's terms, and -1 in m[11]. aspect is
   the screen's, 16:9's 1280/720 by default */
static void perspective(float m[16], float aspect, float f) {
    memset(m, 0, 16 * sizeof *m);
    m[0] = f / aspect;
    m[5] = f;
    m[10] = -1.002f;
    m[11] = -1.f;
    m[14] = -0.2002f;
}
/* the same matrix stored the other way round: its transpose's focal terms, m[0]/m[5] = aspect */
static void perspective_transposed(float m[16], float aspect, float f) {
    perspective(m, aspect, f);
    { float t = m[0]; m[0] = m[5]; m[5] = t; }
}

/* a projection at off in size bytes of zeros is changed there, and only its m[5] */
static int hit_at(size_t off, size_t size, float factor) {
    unsigned char* buf = calloc(1, size);
    float m[16], want[16];
    int at, i;
    if (!buf) return 0;
    perspective(m, 1280.f / 720.f, 1.3f);
    memcpy(buf + off, m, sizeof m);
    memcpy(want, m, sizeof want);
    want[5] = m[5] * factor;
    at = nvn_aspect_y_fix(buf, size, factor, 0);
    if (at != (int)off || memcmp(buf + off, want, sizeof want) != 0) return 0;
    /* everything around it, zeros */
    for (i = 0; i < (int)size; i++)
        if (i < (int)off || i >= (int)off + 64)
            if (buf[i] != 0) return 0;
    free(buf);
    return 1;
}

/* a matrix is left as it is */
static int unchanged(const float m[16], float factor) {
    unsigned char buf[64];
    int at;
    memcpy(buf, m, sizeof *buf * 64);
    at = nvn_aspect_y_fix(buf, sizeof buf, factor, 0);
    return at == -1 && memcmp(buf, m, 64) == 0;
}

/* the guest memory the renderer reads a bank through (nvn_aspect_y_guest): the tests give it one below */
static unsigned char g_guest[4096];
static int g_guest_set;
u32 gmem_r32(u64 gva) {
    u32 w = 0;
    if (g_guest_set && gva + 4 <= sizeof g_guest) memcpy(&w, g_guest + gva, sizeof w);
    return w;
}

int main(void) {
    float m[16];

    /* the log names the offset and both values, once per hit: it is reported before anything else spends the
       log's limit on hits */
    {
        unsigned char buf[96];
        perspective(m, 1.7777778f, 1.2345f);
        memcpy(buf, m, 64);
        memset(g_log, 0, sizeof g_log);
        CHECK(nvn_aspect_y_fix(buf, sizeof buf, 0.9f, 0) == 0);
        CHECK(strstr(g_log, "aspect_y: projection at offset 0") != NULL);
        CHECK(strstr(g_log, "1.2345") != NULL);
    }
    /* a projection of another screen's shape is named in the log and left as it is */
    {
        unsigned char buf[64];
        perspective(m, 1.3333333f, 1.3f);
        memcpy(buf, m, 64);
        memset(g_log, 0, sizeof g_log);
        CHECK(nvn_aspect_y_fix(buf, sizeof buf, 0.9f, 0) == -1);
        CHECK(memcmp(buf, m, 64) == 0);
        CHECK(strstr(g_log, "aspect 1.3333") != NULL);
    }
    memset(g_log, 0, sizeof g_log);

    /* a 16:9 projection at offset 0: 0.9 is 720/800, the stretch a 16:10 viewport gives it */
    CHECK(hit_at(0, 64, 0.9f));
    /* at a 16-byte step inside a longer upload */
    CHECK(hit_at(32, 160, 0.9f));
    CHECK(hit_at(128, 256, 0.9f));
    /* the ratio the other way round */
    {
        unsigned char buf[64];
        perspective_transposed(m, 1280.f / 720.f, 1.3f);
        memcpy(buf, m, 64);
        CHECK(nvn_aspect_y_fix(buf, sizeof buf, 0.9f, 0) == 0);
        CHECK(((float*)(void*)buf)[5] == m[5] * 0.9f);
    }
    /* a 16:10 projection (the game's own, after a port's sizes are its viewport's) is in the window too */
    {
        unsigned char buf[64];
        perspective(m, 1280.f / 800.f, 1.3f);
        memcpy(buf, m, 64);
        CHECK(nvn_aspect_y_fix(buf, sizeof buf, 0.9f, 0) == 0);
    }
    /* a left-handed projection's divide is +1 */
    {
        unsigned char buf[64];
        perspective(m, 1280.f / 720.f, 1.3f);
        m[11] = 1.f;
        memcpy(buf, m, 64);
        CHECK(nvn_aspect_y_fix(buf, sizeof buf, 0.9f, 0) == 0);
    }
    /* two projections in one upload, which is how a game carries one per shader: both are scaled, each once */
    {
        unsigned char buf[192];
        float a[16], b[16];
        perspective(a, 1280.f / 720.f, 1.3f);
        perspective(b, 1280.f / 720.f, 2.6f);
        memset(buf, 0, sizeof buf);
        memcpy(buf + 16, a, 64);
        memcpy(buf + 96, b, 64);
        CHECK(nvn_aspect_y_fix(buf, sizeof buf, 0.9f, 0) == 16); /* it reports the first it changed */
        CHECK(((float*)(void*)buf)[16 / 4 + 5] == a[5] * 0.9f); /* a's m[5], at 16 + 4 * 5 bytes */
        CHECK(((float*)(void*)buf)[96 / 4 + 5] == b[5] * 0.9f); /* b's, and not 0.9 applied twice */
    }

    /* a projection whose divide is a distance rather than 1: the shape Frostpunk's scene camera has, w row's z 10 and
       the z row -9.9 (a 1040-byte upload, offset 112 on the device: [1.13257 0 0 0 | 0 0.63707 0 0 | 0 0 0 -9.9 | 0 0 1
       10], sx/sy = 1.7778) */
    memset(m, 0, sizeof m);
    m[0] = 1.13257f, m[5] = 0.63707f, m[11] = -9.9f, m[14] = 1.f, m[15] = 0.f, m[10] = 0.f;
    {
        float before = m[5];
        CHECK(nvn_aspect_y_fix(m, sizeof m, 0.9f, 0) == 0);
        CHECK(m[5] == before * 0.9f);
    }

    /* a projection in screen pixels: x' = 2x, y' = -2W/H y, w' from the screen's width W (the shape a Frostpunk
       upload of 816 bytes carries at offset 0: [2 0 0 0 | 0 -3.55553 0 0 | 0 0 1.49999 1 | -1280 1280 0.0001 1280],
       m[5]/m[0] = 1.7778). It is the interface's matrix, not the world's — on the console the HUD squashed when it was
       scaled and the picture stayed stretched — so it is named in the log and left alone */
    memset(m, 0, sizeof m);
    m[0] = 2.f, m[5] = -3.55553f, m[10] = 1.49999f, m[11] = 1.f, m[12] = -1280.f, m[13] = 1280.f, m[14] = 0.0001f,
    m[15] = 1280.f;
    CHECK(unchanged(m, 0.9f));
    /* an orthographic interface matrix of the same pixel width: no divide, so not touched */
    memset(m, 0, sizeof m);
    m[0] = 2.f, m[5] = -3.55553f, m[10] = 1.f, m[15] = 1.f, m[12] = -1.f, m[13] = 1.f;
    CHECK(unchanged(m, 0.9f));

    /* what is not a projection */
    memset(m, 0, sizeof m);
    m[0] = m[5] = m[10] = m[15] = 1.f; /* identity */
    CHECK(unchanged(m, 0.9f));
    memset(m, 0, sizeof m);
    m[0] = 2.f, m[5] = 3.f, m[10] = 2.f, m[15] = 1.f, m[12] = 4.f, m[13] = -7.f, m[14] = 0.5f; /* a model's affine */
    CHECK(unchanged(m, 0.9f));
    memset(m, 0, sizeof m);
    m[0] = 1.f / 1.7778f, m[5] = 1.f, m[10] = -0.001f, m[15] = 1.f; /* orthographic */
    CHECK(unchanged(m, 0.9f));
    perspective(m, 1.3333333f, 1.3f); /* 4:3, another screen's */
    CHECK(unchanged(m, 0.9f));
    perspective(m, 2.3333333f, 1.3f); /* 21:9 */
    CHECK(unchanged(m, 0.9f));
    perspective(m, 1.7777778f, 1.3f);
    m[15] = 1.f; /* a combined view-projection: the projection's own m[5] is not the stretch's */
    CHECK(unchanged(m, 0.9f));
    /* a focal term that isn't positive */
    perspective(m, 1.7777778f, 1.3f);
    m[5] = -1.3f;
    CHECK(unchanged(m, 0.9f));
    /* a NaN anywhere in the shape, and the -1 that says it is a perspective */
    perspective(m, 1.7777778f, 1.3f);
    m[0] = NAN;
    CHECK(unchanged(m, 0.9f));
    perspective(m, 1.7777778f, 1.3f);
    m[11] = NAN;
    CHECK(unchanged(m, 0.9f));
    perspective(m, 1.7777778f, 1.3f);
    m[14] = NAN;
    CHECK(unchanged(m, 0.9f));
    perspective(m, 1.7777778f, 1.3f);
    m[3] = NAN;
    CHECK(unchanged(m, 0.9f));
    perspective(m, 1.7777778f, 1.3f);
    m[12] = NAN;
    CHECK(unchanged(m, 0.9f));

    /* off, and 1: no byte changes and nothing is reported */
    perspective(m, 1.7777778f, 1.3f);
    CHECK(unchanged(m, 0.f));
    CHECK(unchanged(m, 1.f));
    {
        unsigned char buf[64];
        memcpy(buf, m, 64);
        CHECK(nvn_aspect_y_fix(buf, sizeof buf, -0.9f, 0) == -1);
        CHECK(memcmp(buf, m, 64) == 0);
    }
    /* an upload shorter than a matrix, and no upload at all */
    CHECK(nvn_aspect_y_fix(NULL, 64, 0.9f, 0) == -1);

    /* the scan of a bank the GPU reads straight from guest memory (nvn_aspect_y_guest) */
    {
        float gm[16];
        perspective(gm, 1280.f / 720.f, 1.3f);
        memcpy(g_guest + 112, gm, sizeof gm);
        g_guest_set = 1;
        CHECK(nvn_aspect_y_guest(112, 64, 0) == 1);
        CHECK(nvn_aspect_y_guest(112, 48, 0) == 0); /* too short for a matrix */
        CHECK(nvn_aspect_y_guest(0, 64, 0) == 0);   /* the projection is at 112, and 0 is zeros */
        memset(g_guest, 0, sizeof g_guest);
        CHECK(nvn_aspect_y_guest(0, 4096, 0) == 0);
        CHECK(nvn_aspect_y_guest(0, 0, 0) == 0);
        g_guest_set = 0;
    }

    printf("ok\n");
    return 0;
}
