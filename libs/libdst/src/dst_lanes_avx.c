/**
 * @file dst_lanes_avx.c
 * @brief 128-bit integer variant of the lane decoder (built with avx enabled)
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#include "dst_lanes_internal.h"

#if DST_LANES_X86
#define VECTOR_BITS 128
#define IMPL_NAME dst_lanes_avx
#include "dst_lanes_template.h"
#endif
