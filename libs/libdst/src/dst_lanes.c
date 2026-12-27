/**
 * @file dst_lanes.c
 * @brief Variant selection and frame eligibility for the lane decoder
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#include "dst_lanes.h"
#include "dst_lanes_internal.h"

#include <stdlib.h>
#include <string.h>

#if DST_LANES_X86

#ifdef _MSC_VER
#include <intrin.h>

typedef struct {
    int sse41, avx, avx2;
} cpu_t;

static cpu_t detect(void)
{
    cpu_t cpu = { 0, 0, 0 };
    int r[4], last;

    __cpuid(r, 0);
    last = r[0];
    __cpuid(r, 1);
    cpu.sse41 = (r[2] >> 9) & (r[2] >> 19) & 1;                     /* SSSE3, SSE4.1 */
    cpu.avx = (r[2] & (3 << 27)) == (3 << 27) && (_xgetbv(0) & 6) == 6;
    if (cpu.avx && last >= 7) {
        __cpuidex(r, 7, 0);
        cpu.avx2 = (r[1] >> 5) & 1;
    }
    return cpu;
}
#define HAS(feature) (detect().feature)
#else
#define HAS_sse41 (__builtin_cpu_supports("sse4.1") && __builtin_cpu_supports("ssse3"))
#define HAS_avx __builtin_cpu_supports("avx")
#define HAS_avx2 __builtin_cpu_supports("avx2")
#define HAS(feature) (HAS_##feature)
#endif

/* Part of x86-64, but 32-bit builds also start on CPUs without it */
#ifdef __i386__
#define HAS_SSE2 __builtin_cpu_supports("sse2")
#else
#define HAS_SSE2 1
#endif

const dst_lanes_impl_t *dst_lanes_variant(int index)
{
#ifndef _MSC_VER
    __builtin_cpu_init();
#endif
    if (HAS(avx2) && index-- == 0)
        return &dst_lanes_avx2;
    if (HAS(avx) && index-- == 0)
        return &dst_lanes_avx;
    if (HAS(sse41) && index-- == 0)
        return &dst_lanes_sse41;
    return HAS_SSE2 && index == 0 ? &dst_lanes_sse2 : NULL;
}

#elif DST_LANES_NEON

#if defined(__ARM_NEON) || defined(_M_ARM64)
#define HAS_NEON 1
#else
/* Hard-float 32-bit Linux targets include CPUs without NEON */
#include <sys/auxv.h>
#include <asm/hwcap.h>
#define HAS_NEON ((getauxval(AT_HWCAP) & HWCAP_NEON) != 0)
#endif

const dst_lanes_impl_t *dst_lanes_variant(int index)
{
    return HAS_NEON && index == 0 ? &dst_lanes_neon : NULL;
}

#else

const dst_lanes_impl_t *dst_lanes_variant(int index)
{
    (void)index;
    return NULL;
}

#endif

const dst_lanes_impl_t *dst_lanes_select(void)
{
    return dst_lanes_variant(0);
}

void dst_lanes_second_difference(const dst_frame_t *frame, int filter,
                                 int16_t diff[DST_LANES_DIFF_LENGTH])
{
    int i, order;

    memset(diff, 0, DST_LANES_DIFF_LENGTH * sizeof(*diff));
    for (i = 0; i < (int)frame->header.filters.length[filter]; i++)
        diff[i] = (int16_t)frame->header.filters.coeff[filter][i];
    for (order = 0; order < 2; order++)
        for (i = DST_LANES_DIFF_LENGTH - 1; i > 0; i--)
            diff[i] = (int16_t)(diff[i] - diff[i - 1]);
}

int dst_lanes_tail_fits(const int16_t diff[DST_LANES_DIFF_LENGTH], int first_tap)
{
    int i, negative = 0, total = 0;

    for (i = first_tap; i < DST_LANES_DIFF_LENGTH; i++) {
        total += abs(diff[i]);
        if (diff[i] < 0)
            negative -= diff[i];
    }
    /* Running sums live in unsigned bytes, biased by the negative weight,
     * and that bias is later applied as a signed byte. */
    return total <= 255 && negative <= 128;
}

/** The coder keeps its code below its range, unless damage starts it off outside:
 *  12 bits of all ones. Lanes have no headroom for the values that follow. */
static int code_starts_in_range(const dst_frame_t *frame)
{
    const uint8_t *code = frame->data + (frame->header.code_position >> 3);
    uint32_t window;

    if (frame->header.code_position >= (uint32_t)frame->size * 8)
        return 1;
    window = (uint32_t)code[0] << 16 | (uint32_t)code[1] << 8 | code[2];
    return (window >> (12 - (frame->header.code_position & 7)) & 0xFFF) != 0xFFF;
}

int dst_lanes_supports(const dst_frame_t *frame, int channels, int samples)
{
    int16_t diff[DST_LANES_DIFF_LENGTH];
    int i;

    if (channels < 2 || samples % 64 || !code_starts_in_range(frame))
        return 0;
    for (i = 0; i < (int)frame->header.filters.elements; i++) {
        dst_lanes_second_difference(frame, i, diff);
        if (!dst_lanes_tail_fits(diff, DST_LANES_WIDE_TAPS))
            return 0;
    }
    return 1;
}
