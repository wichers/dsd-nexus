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

static int has_avx(int want_avx2)
{
    int r[4];

    __cpuid(r, 0);
    if (r[0] < 7)
        return 0;
    __cpuid(r, 1);
    if ((r[2] & (3 << 27)) != (3 << 27) || (_xgetbv(0) & 6) != 6)
        return 0;
    if (!want_avx2)
        return 1;
    __cpuidex(r, 7, 0);
    return (r[1] >> 5) & 1;
}
#else
static int has_avx(int want_avx2)
{
    __builtin_cpu_init();
    return want_avx2 ? __builtin_cpu_supports("avx2") : __builtin_cpu_supports("avx");
}
#endif

const dst_lanes_impl_t *dst_lanes_select(void)
{
    if (has_avx(1))
        return &dst_lanes_avx2;
    if (has_avx(0))
        return &dst_lanes_avx;
    return NULL;
}

#else

const dst_lanes_impl_t *dst_lanes_select(void)
{
    return NULL;
}

#endif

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
