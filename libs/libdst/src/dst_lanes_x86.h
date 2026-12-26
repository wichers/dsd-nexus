/**
 * @file dst_lanes_x86.h
 * @brief x86-64 vector operations for the lane decoder
 *
 * The includer defines VECTOR_BITS (128 or 256) and X86_LEVEL: 20 for SSE2,
 * 41 for SSE4.1 (with SSSE3) and anything newer. The operations are documented
 * in dst_lanes_template.h.
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#include <immintrin.h>

#if VECTOR_BITS == 256
typedef __m256i vec;
#define LANES 32
#define OP(name) _mm256_##name
#define SPLAT128(x) _mm256_broadcastsi128_si256(x)
#define AND _mm256_and_si256
#define ANDNOT _mm256_andnot_si256
#define OR _mm256_or_si256
#define XOR _mm256_xor_si256
#define ZERO _mm256_setzero_si256()
#define LOADU(p) _mm256_loadu_si256((const vec *)(p))
#else
typedef __m128i vec;
#define LANES 16
#define OP(name) _mm_##name
#define SPLAT128(x) (x)
#define AND _mm_and_si128
#define ANDNOT _mm_andnot_si128
#define OR _mm_or_si128
#define XOR _mm_xor_si128
#define ZERO _mm_setzero_si128()
#define LOADU(p) _mm_loadu_si128((const vec *)(p))
#endif

/* Pins the statement order of phase(), and keeps the compiler from rewriting
 * sign-bit blends into compare + blend. */
#if defined(__GNUC__)
#define PIN(v) __asm__("" : "+x"(v))
#else
#define PIN(v) ((void)0)
#endif

#define SPLAT8(x) OP(set1_epi8)((char)(x))
#define SPLAT16(x) OP(set1_epi16)((short)(x))
#define ADD8 OP(add_epi8)
#define SUB8 OP(sub_epi8)
#define ADD16 OP(add_epi16)
#define SUB16 OP(sub_epi16)
#define MUL16 OP(mullo_epi16)
#define SHR16(x, n) OP(srli_epi16)(x, n)
#define SIGN16(x) OP(srai_epi16)(x, 15)
#define GT16 OP(cmpgt_epi16)
#define LO8 OP(unpacklo_epi8)
#define HI8 OP(unpackhi_epi8)
#define WIDEN_LO(x) LO8(x, ZERO)
#define WIDEN_HI(x) HI8(x, ZERO)
#define PACK_MASKS OP(packs_epi16)

#define ANY_ZERO16(x) OP(movemask_epi8)(OP(cmpeq_epi16)(x, ZERO))

#if X86_LEVEL >= 41
#define BLEND8(no, yes, mask) OP(blendv_epi8)(no, yes, mask)
#else
#define BLEND8(no, yes, mask) OR(AND(mask, yes), ANDNOT(mask, no))
#endif

typedef struct {
    vec index_max;      /* largest result of table_index() */
    vec index_half;     /* largest one without the highest bit */
#if X86_LEVEL >= 41
    vec two;
    vec quantise;       /* top 4 bits of a 12-bit range, rounded as the standard specifies */
    vec norm_hi;        /* 2^shift - 1, by range >> 8 and, below 256, by range >> 4 */
    vec norm_lo;
    vec only_below_256;
#else
    vec one;
#endif
} constants_t;

/** Whether an index into a table of this length is scaled by 8. */
#define SCALED(length) ((length) <= 16)

static void set_constants(constants_t *k, int length)
{
    const int scale = SCALED(length) ? 8 : 1;
    int half = 1;

    while (half * 2 < length)
        half *= 2;
    k->index_max = SPLAT8(length * scale - 1);
    k->index_half = SPLAT8(half * scale - 1);
#if X86_LEVEL >= 41
    k->two = SPLAT8(2);
    k->quantise = SPLAT128(_mm_setr_epi8(8, 9, 9, 9, 10, 11, 11, 11,
                                         12, 13, 13, 13, 14, 15, 15, 15));
    k->norm_hi = SPLAT128(_mm_setr_epi8(0, 7, 3, 3, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0));
    k->norm_lo = SPLAT128(_mm_setr_epi8(-1, 127, 63, 63, 31, 31, 31, 31,
                                        15, 15, 15, 15, 15, 15, 15, 15));
    k->only_below_256 = SPLAT16(0x8070);
#else
    k->one = SPLAT16(1);
#endif
}

/*============================================================================
 * Prediction
 *============================================================================*/

#if X86_LEVEL >= 41
/* Byte pairs (2, -bias), multiplied with (sum, 2) */
#define UNBIAS(bias) ((int)((unsigned)-(bias) << 8 | 2))
#define DOUBLE_LO(k, sum, unbias) OP(maddubs_epi16)(LO8(sum, (k)->two), unbias)
#define DOUBLE_HI(k, sum, unbias) OP(maddubs_epi16)(HI8(sum, (k)->two), unbias)
#else
#define UNBIAS(bias) (-2 * (bias))
#define DOUBLE_LO(k, sum, unbias) ADD16(OP(slli_epi16)(WIDEN_LO(sum), 1), unbias)
#define DOUBLE_HI(k, sum, unbias) ADD16(OP(slli_epi16)(WIDEN_HI(sum), 1), unbias)
#endif

static sa_always_inline vec abs8(vec x)
{
#if X86_LEVEL >= 41
    return OP(abs_epi8)(x);
#else
    return OP(min_epu8)(x, SUB8(ZERO, x));
#endif
}

static sa_always_inline vec abs16(vec x)
{
#if X86_LEVEL >= 41
    return OP(abs_epi16)(x);
#else
    return OP(max_epi16)(x, SUB16(ZERO, x));
#endif
}

static sa_always_inline vec table_index(const constants_t *k, vec p0, vec p1, int scaled)
{
    if (scaled)
        /* saturation is harmless: it lands beyond the last entry */
        return OP(min_epu8)(abs8(OP(packs_epi16)(p0, p1)), k->index_max);
    return OP(min_epu8)(OP(packus_epi16)(SHR16(abs16(p0), 3), SHR16(abs16(p1), 3)),
                        k->index_max);
}

/* Before AVX2, blendv competes with additions for the same two ports */
#ifndef LOOKUP_XOR_FORM
#define LOOKUP_XOR_FORM (VECTOR_BITS == 128)
#endif

#if LOOKUP_XOR_FORM
#define LOOKUP8(even, odd, bit) XOR(even, AND(odd, bit))
#else
#define LOOKUP8 BLEND8          /* by the sign bit */
#endif

static sa_always_inline vec index_bit(const constants_t *k, vec index, int bit, int length, int scaled)
{
    const int position = bit + (scaled ? 3 : 0);
    vec m = position < 7 ? OP(slli_epi16)(index, 7 - position) : index;

    if (LOOKUP_XOR_FORM) {
        if ((length - 1) >> bit == 1)       /* the highest bit */
            m = OP(cmpgt_epi8)(index, k->index_half);
        else
            m = OP(cmpgt_epi8)(ZERO, m);
    }
    PIN(m);
    return m;
}

/*============================================================================
 * Arithmetic decoding
 *============================================================================*/

static sa_always_inline vec interval(const constants_t *k, vec range, vec prob)
{
#if X86_LEVEL >= 41
    return OP(maddubs_epi16)(prob, OP(shuffle_epi8)(k->quantise, SHR16(range, 7)));
#else
    return MUL16(prob, OR(SHR16(range, 8), AND(SHR16(range, 7), k->one)));
#endif
}

/* Shifts are multiplications by a power of two */
#define SHIFT_UP MUL16
#define SHIFT_IN OP(mulhi_epu16)

static sa_always_inline void shift_counts(const constants_t *k, vec r0, vec r1, vec up[2], vec in[2])
{
#if X86_LEVEL >= 41
    const vec ones = OP(cmpeq_epi16)(r0, r0);
    vec m0, m1;

    m0 = OP(adds_epu8)(SHR16(r0, 4), k->only_below_256);
    m1 = OP(adds_epu8)(SHR16(r1, 4), k->only_below_256);
    m0 = OR(OP(shuffle_epi8)(k->norm_hi, SHR16(r0, 8)), OP(shuffle_epi8)(k->norm_lo, m0));
    m1 = OR(OP(shuffle_epi8)(k->norm_hi, SHR16(r1, 8)), OP(shuffle_epi8)(k->norm_lo, m1));
    m0 = SUB16(m0, ones);
    m1 = SUB16(m1, ones);
#else
    /* Bit n of 2^shift - 1 is set if range < 2048 >> n */
    const vec x = XOR(OP(packus_epi16)(SHR16(r0, 4), SHR16(r1, 4)), SPLAT8(-128));
    vec m = AND(OP(cmpgt_epi8)(ZERO, x), SPLAT8(1)), m0, m1;
    int n;

    UNROLL(8)
    for (n = 1; n < 8; n++)
        m = OR(m, AND(OP(cmpgt_epi8)(SPLAT8((128 >> n) - 128), x), SPLAT8(1 << n)));
    m0 = ADD16(WIDEN_LO(m), k->one);
    m1 = ADD16(WIDEN_HI(m), k->one);
#endif
    PIN(m0);
    PIN(m1);
    up[0] = in[0] = m0;
    up[1] = in[1] = m1;
}

static sa_always_inline void join_shifts(vec up[2], vec in[2], const vec first[2])
{
    up[0] = in[0] = MUL16(up[0], first[0]);
    up[1] = in[1] = MUL16(up[1], first[1]);
}

static sa_always_inline void split_words(const uint64_t w[LANES / 4], vec *high, vec *low)
{
#if VECTOR_BITS == 256
    const vec a = _mm256_set_epi64x((int64_t)w[5], (int64_t)w[4], (int64_t)w[1], (int64_t)w[0]);
    const vec b = _mm256_set_epi64x((int64_t)w[7], (int64_t)w[6], (int64_t)w[3], (int64_t)w[2]);
#else
    const vec a = _mm_set_epi64x((int64_t)w[1], (int64_t)w[0]);
    const vec b = _mm_set_epi64x((int64_t)w[3], (int64_t)w[2]);
#endif

    *high = OP(packs_epi32)(OP(srai_epi32)(a, 16), OP(srai_epi32)(b, 16));
    *low = OP(packs_epi32)(OP(srai_epi32)(OP(slli_epi32)(a, 16), 16),
                           OP(srai_epi32)(OP(slli_epi32)(b, 16), 16));
}

/*============================================================================
 * Data layout
 *============================================================================*/

typedef __m128i part_t;
#define PART_LOADU(p) _mm_loadu_si128((const part_t *)(p))
#define PART_ADD8 _mm_add_epi8

#if VECTOR_BITS == 256
#define LOAD_PARTS(p, stride)                                                       \
    _mm256_inserti128_si256(_mm256_castsi128_si256(*(const __m128i *)(p)),          \
                            *(const __m128i *)((p) + 16 * (stride)), 1)
#define LOAD_ROW LOADU
#define SKIP4(x, y) OP(alignr_epi8)(_mm256_permute2x128_si256(x, y, 0x21), x, 4)
#define WIDEN_FIRST(x) _mm256_cvtepu8_epi16(_mm256_castsi256_si128(x))
#define WIDEN_LAST(x) _mm256_cvtepu8_epi16(_mm256_extracti128_si256(x, 1))
#else
#define LOAD_PARTS(p, stride) (*(const vec *)(p))
#define LOAD_ROW(p) (*(const vec *)(p))
#if X86_LEVEL >= 41
#define SKIP4(x, y) OP(alignr_epi8)(y, x, 4)
#else
#define SKIP4(x, y) OR(OP(srli_si128)(x, 4), OP(slli_si128)(y, 12))
#endif
#define WIDEN_FIRST WIDEN_LO
#define WIDEN_LAST WIDEN_HI
#endif

static sa_always_inline void store_interleaved(uint8_t *out, const uint8_t *a, const uint8_t *b)
{
    _mm_storeu_si128((__m128i *)out, _mm_unpacklo_epi8(_mm_loadl_epi64((const __m128i *)a),
                                                       _mm_loadl_epi64((const __m128i *)b)));
}
