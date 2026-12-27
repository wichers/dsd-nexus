/**
 * @file dst_lanes_internal.h
 * @brief Declarations shared by the lane decoder variants
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#ifndef DST_LANES_INTERNAL_H
#define DST_LANES_INTERNAL_H

#include "dst_lanes.h"

#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__)
#define DST_LANES_X86 1
#else
#define DST_LANES_X86 0
#endif

/* The lanes overlay arrays on vectors, in little-endian order */
#if defined(_M_ARM64) ||                                                   \
    (!defined(__ARM_BIG_ENDIAN) &&                                         \
     (defined(__aarch64__) || defined(__ARM_NEON) ||                       \
      (defined(__linux__) && defined(__ARM_PCS_VFP))))
#define DST_LANES_NEON 1
#else
#define DST_LANES_NEON 0
#endif

/** Taps of a twice-differenced filter (two more than the filter), padded. */
#define DST_LANES_DIFF_LENGTH 136

/** Leading taps kept in 16 bits: normally, and for filters with an abrupt end. */
#define DST_LANES_NARROW_TAPS 2
#define DST_LANES_WIDE_TAPS 6

/** The variants the running CPU supports, fastest first; NULL past the last. */
const dst_lanes_impl_t *dst_lanes_variant(int index);

void dst_lanes_second_difference(const dst_frame_t *frame, int filter,
                                 int16_t diff[DST_LANES_DIFF_LENGTH]);
int dst_lanes_tail_fits(const int16_t diff[DST_LANES_DIFF_LENGTH], int first_tap);

#if DST_LANES_X86
extern const dst_lanes_impl_t dst_lanes_sse2;
extern const dst_lanes_impl_t dst_lanes_sse41;
extern const dst_lanes_impl_t dst_lanes_avx;
extern const dst_lanes_impl_t dst_lanes_avx2;
#endif
#if DST_LANES_NEON
extern const dst_lanes_impl_t dst_lanes_neon;
#endif

#endif /* DST_LANES_INTERNAL_H */
