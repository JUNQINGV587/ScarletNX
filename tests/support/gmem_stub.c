/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the ScarletNX contributors */
/* gmem_r32 for a test that links a renderer source which reads guest memory but maps none: a read is 0. The tests that
   use this exercise the upload path (nvn_aspect.c's nvn_aspect_y_upload), which never reads guest memory; the guest
   scan (nvn_aspect_y_guest) is what reads, and needs the memory of a running game. */
#include "nx/gpu/gpu.h"

u32 gmem_r32(u64 gva) { return (void)gva, 0; }