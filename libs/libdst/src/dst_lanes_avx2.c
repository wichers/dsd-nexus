/**
 * @file dst_lanes_avx2.c
 * @brief 256-bit integer variant of the lane decoder (built with avx2 enabled)
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#include "dst_lanes_internal.h"

#if DST_LANES_X86
#define VECTOR_BITS 256
#define IMPL_NAME dst_lanes_avx2
#include "dst_lanes_template.h"
#endif
