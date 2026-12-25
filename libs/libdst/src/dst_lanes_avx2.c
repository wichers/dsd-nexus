/**
 * @file dst_lanes_avx2.c
 * @brief 256-bit lane decoder variant (built with AVX2 enabled)
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#include "dst_lanes_internal.h"

#if DST_LANES_X86
#include "dst_lanes_compiler.h"
#define IMPL_NAME dst_lanes_avx2
#define VECTOR_BITS 256
#define X86_LEVEL 41
#include "dst_lanes_x86.h"
#include "dst_lanes_template.h"
#endif
