/**
 * @file dst_lanes_sse2.c
 * @brief Lane decoder variant for x86 CPUs with SSE2, which every x86-64 CPU has
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#include "dst_lanes_internal.h"

#if DST_LANES_X86
#include "dst_lanes_compiler.h"
#define IMPL_NAME dst_lanes_sse2
#define VECTOR_BITS 128
#define X86_LEVEL 20
#include "dst_lanes_x86.h"
#include "dst_lanes_template.h"
#endif
