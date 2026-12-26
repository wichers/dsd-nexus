/**
 * @file dst_lanes_compiler.h
 * @brief Compiler support for the lane decoder variants
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#ifndef DST_LANES_COMPILER_H
#define DST_LANES_COMPILER_H

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <libsautil/attributes.h>
#include <libsautil/mem.h>

#if defined(__GNUC__)
#define PRAGMA(x) _Pragma(#x)
#define UNROLL(n) PRAGMA(GCC unroll n)
#define unlikely(x) __builtin_expect(!!(x), 0)
#define trailing_zeros32(x) __builtin_ctz(x)
#define leading_zeros32(x) __builtin_clz(x)
#define byteswap64(x) __builtin_bswap64(x)
#define ALIGNED(n) __attribute__((aligned(n)))
/* Has an address computed once, instead of in every access through it */
#define PIN_POINTER(p) __asm__("" : "+r"(p))
#else
#include <intrin.h>
#define UNROLL(n)
#define unlikely(x) (x)
#define byteswap64(x) _byteswap_uint64(x)
#define ALIGNED(n) __declspec(align(n))
#define PIN_POINTER(p) ((void)0)

static __forceinline int trailing_zeros32(uint32_t x)
{
    unsigned long bit;

    _BitScanForward(&bit, x);
    return (int)bit;
}

static __forceinline int leading_zeros32(uint32_t x)
{
    unsigned long bit;

    _BitScanReverse(&bit, x);
    return 31 - (int)bit;
}
#endif

#endif /* DST_LANES_COMPILER_H */
