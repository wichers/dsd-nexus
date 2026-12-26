/**
 * @file dst_lanes_sse41.c
 * @brief Lane decoder variant for SSE4.1 (built with it enabled)
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#include "dst_lanes_internal.h"

#if DST_LANES_X86
#include "dst_lanes_compiler.h"
#define IMPL_NAME dst_lanes_sse41
#define VECTOR_BITS 128
#define X86_LEVEL 41
#include "dst_lanes_x86.h"
#include "dst_lanes_template.h"
#endif
