/**
 * @file dst_lanes_neon.c
 * @brief Lane decoder variant for ARM (built with NEON enabled)
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#include "dst_lanes_internal.h"

#if DST_LANES_NEON
#include "dst_lanes_compiler.h"
#define IMPL_NAME dst_lanes_neon
#include "dst_lanes_arm.h"
#include "dst_lanes_template.h"
#endif
