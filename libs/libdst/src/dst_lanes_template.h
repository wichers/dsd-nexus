/**
 * @file dst_lanes_template.h
 * @brief Lane decoder body, instantiated per vector width
 *
 * The includer defines VECTOR_BITS (128 or 256) and IMPL_NAME.
 *
 * Prediction. A DST predictor is a FIR over the last 128 output bits:
 *     P[n] = sum c[j] * x[n-1-j],  x = +1/-1
 * Encoders emit coefficients that sample a smooth curve, so the second
 * difference d of c is tiny, and P can be computed exactly as
 *     P[n] = 2 P[n-1] - P[n-2] + sum d[j] * x[n-1-j]
 * As sum d[j] == 0, that sum equals 2 * sum d[j] * b[n-1-j] with b the bits
 * 0/1. All but the leading taps then fit unsigned bytes once biased by the
 * total negative weight; dst_lanes_supports() rejects filters that do not.
 *
 * The byte part of each prediction is accumulated in three ranges:
 *  - bits before the current 32-bit block: per lane, by adding one table row
 *    per 4 bits to the predictions of the samples that follow (fir_blocks);
 *  - bits inside the block: across lanes, by masked adds (push_*);
 *  - the leading taps, in 16 bits, inside the sample loop (phase).
 *
 * Arithmetic decoding. Interval, code and prediction use 16 bits per lane, two
 * vectors ("halves") per group; probabilities and output bits use one byte per
 * lane. Each lane buffers upcoming code bits in win1:win0, terminated by a
 * marker bit, and all lanes of a half are refilled when one runs low.
 *
 * phase() interleaves the arithmetic decoding of one channel with the
 * prediction of the next. The two are independent and similarly long, and out
 * of order execution does not reach far enough to overlap them by itself.
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#include <immintrin.h>
#include <stdlib.h>
#include <string.h>

#include <libsautil/attributes.h>
#include <libsautil/mem.h>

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

#define ADD8 OP(add_epi8)
#define ADD16 OP(add_epi16)
#define SUB16 OP(sub_epi16)
#define MUL16 OP(mullo_epi16)
#define MULHI16 OP(mulhi_epu16)

#if defined(__GNUC__)
#define PRAGMA(x) _Pragma(#x)
#define UNROLL(n) PRAGMA(GCC unroll n)
#define unlikely(x) __builtin_expect(!!(x), 0)
/* Pins the statement order of phase(), and keeps the compiler from rewriting
 * sign-bit blends into compare + blend. */
#define PIN(v) __asm__("" : "+x"(v))
#define trailing_zeros32(x) __builtin_ctz(x)
#define leading_zeros32(x) __builtin_clz(x)
#define byteswap64(x) __builtin_bswap64(x)
#define ALIGNED(n) __attribute__((aligned(n)))
#else
#include <intrin.h>
#define UNROLL(n)
#define unlikely(x) (x)
#define PIN(v) ((void)0)
#define trailing_zeros32(x) _tzcnt_u32(x)
#define leading_zeros32(x) _lzcnt_u32(x)
#define byteswap64(x) _byteswap_uint64(x)
#define ALIGNED(n) __declspec(align(n))
#endif

#define HALF_LANES (LANES / 2)
#define BLOCK 32                /* samples between two fir_blocks() */
#define STEP 4                  /* samples per kernel call */
#define ROW 160                 /* bytes per table row */
#define LAST_TAP (DST_MAX_FILTER_LENGTH + 1)
#define EXTRA_TAPS (DST_LANES_WIDE_TAPS - DST_LANES_NARROW_TAPS)
#define HISTORY DST_LANES_WIDE_TAPS

typedef struct {
    vec pred[2], slope[2];              /* P[n], P[n] - P[n-1] */
    vec tap0[2], tap1[2];               /* 2 d[0], 2 d[1] */
    vec unbias[2];                      /* byte pairs (2, -bias) */
    vec half_length[2];                 /* samples decoded at probability 1/2 */
    vec extra_tap[EXTRA_TAPS][2];
    vec diff8[BLOCK];                   /* byte taps */
    vec bit16[2][HISTORY + BLOCK];      /* decoded bits as 16-bit masks */
    vec bit8[BLOCK];                    /* decoded bits as byte masks */
    vec fir[BLOCK];                     /* biased byte sums */
    vec out[BLOCK / 8];                 /* packed output of this block */
    vec out_pair[2 * BLOCK / 8];        /* packed output of two blocks */
    vec prob[DST_MAX_PROB_LENGTH];
} channel_t;

struct dst_lanes_s {
    vec range[2], code[2], win1[2], win0[2];
    channel_t channel[DST_MAX_CHANNELS];
    ALIGNED(64) uint8_t future[LANES][DST_MAX_CHANNELS][256];
    ALIGNED(64) uint8_t table[DST_MAX_CHANNELS][LANES][16][ROW];
    uint16_t row_offset[DST_MAX_CHANNELS][BLOCK / 8][2][LANES];
    const uint8_t *rows[LANES][DST_MAX_CHANNELS];
    uint8_t bias[LANES][DST_MAX_CHANNELS];
    uint32_t position[LANES], end[LANES];
    const uint8_t *input[LANES];
    int wide;
    void *allocation;
};

/* Byte lane l sits in half HALF_OF(l), element ELEMENT_OF(l): the order that
 * unpacklo/unpackhi and packs use. Refill state is indexed by "slot". */
#define HALF_OF(l) (((l) >> 3) & 1)
#define ELEMENT_OF(l) (((l) & 7) | (((l) >> 4) << 3))

#define SET16(v, e, x) (((int16_t *)&(v))[e] = (int16_t)(x))
#define SET8(v, e, x) (((uint8_t *)&(v))[e] = (uint8_t)(x))

static inline uint64_t read_be64(const uint8_t *p)
{
    uint64_t x;

    memcpy(&x, p, 8);
    return byteswap64(x);
}

/*============================================================================
 * Arithmetic code window
 *============================================================================*/

static sa_noinline void refill(dst_lanes_t *s, int half, vec *win1, vec *win0,
                               const vec *previous_win0)
{
    ALIGNED(32) uint16_t hi[HALF_LANES], lo[HALF_LANES], prev[HALF_LANES];
    uint64_t w[HALF_LANES / 2];
    vec a, b;
    int i;

    *(vec *)hi = *win1;
    *(vec *)lo = *win0;
    *(vec *)prev = *previous_win0;

    for (i = 0; i < HALF_LANES; i++) {
        int slot = half * HALF_LANES + i;
        uint32_t left = (uint32_t)hi[i] << 16 | lo[i];
        uint32_t next, fresh;

        /* Exactly 16 bits consumed at once: the multiplier overflowed to 0 */
        if (unlikely(!left))
            left = (uint32_t)prev[i] << 16;
        next = s->position[slot] - (31 - trailing_zeros32(left));
        if (next > s->end[slot])
            next = s->end[slot];
        fresh = (uint32_t)((read_be64(s->input[slot] + (next >> 3)) << (next & 7)) >> 32) | 1;
        s->position[slot] = next + 31;
        if (i & 1)
            w[i >> 1] |= (uint64_t)fresh << 32;
        else
            w[i >> 1] = fresh;
    }
#if VECTOR_BITS == 256
    a = _mm256_set_epi64x(w[5], w[4], w[1], w[0]);
    b = _mm256_set_epi64x(w[7], w[6], w[3], w[2]);
#else
    a = _mm_set_epi64x(w[1], w[0]);
    b = _mm_set_epi64x(w[3], w[2]);
#endif
    *win1 = OP(packus_epi32)(OP(srli_epi32)(a, 16), OP(srli_epi32)(b, 16));
    *win0 = OP(packus_epi32)(AND(a, OP(set1_epi32)(0xffff)), AND(b, OP(set1_epi32)(0xffff)));
}

/*============================================================================
 * Sample loop
 *============================================================================*/

typedef struct {
    vec range[2], code[2], win1[2], win0[2];
} coder_t;

typedef struct {
    vec prob[2], sign[2];
} prediction_t;

/** Compile-time shape of a kernel. */
typedef struct {
    int prob_length;    /* table length all lanes are padded to */
    int wide;           /* filters need the extra 16-bit taps */
    int start;          /* half-probability samples may occur */
    int stereo;
} shape_t;

/* How a phase updates the code window: every phase, or once per two phases. */
enum { WINDOW_EACH, WINDOW_FIRST, WINDOW_SECOND };

#define AT(field, i) (((vec *)((char *)(ch->field) + offset))[i])
#define BIT16(half, i) AT(bit16[half], HISTORY + (i))

static sa_always_inline vec index_bit(vec index, int bit, int scaled)
{
    int shift = 7 - bit - (scaled ? 3 : 0);
    vec m = shift ? OP(slli_epi16)(index, shift) : index;

    PIN(m);
    return m;
}

/**
 * Decode one sample of channel `ac` with the prediction in `in` (if ac), and
 * predict sample `pr_i` of channel `pr` into `next` (if pr).
 */
static sa_always_inline void phase(dst_lanes_t *s, coder_t *c, const shape_t shape,
                                   intptr_t offset, int time, int window,
                                   channel_t *ac, int ac_i, const prediction_t *in,
                                   channel_t *pr, int pr_i, prediction_t *next,
                                   vec carry[2], vec bits[2], int bits_valid)
{
    /* top 4 bits of the normalised range, rounded as the standard specifies */
    const vec quantise = SPLAT128(_mm_setr_epi8(8, 9, 9, 9, 10, 11, 11, 11,
                                                12, 13, 13, 13, 14, 15, 15, 15));
    /* 2^shift - 1, by range >> 8 and, below 256, by range >> 4 */
    const vec norm_hi = SPLAT128(_mm_setr_epi8(0, 7, 3, 3, 1, 1, 1, 1,
                                               0, 0, 0, 0, 0, 0, 0, 0));
    const vec norm_lo = SPLAT128(_mm_setr_epi8(-1, 127, 63, 63, 31, 31, 31, 31,
                                               15, 15, 15, 15, 15, 15, 15, 15));
    const vec only_below_256 = OP(set1_epi16)((short)0x8070);
    const vec ones = OP(set1_epi16)(-1);
    const int length = shape.prob_length;
    const int scaled = length <= 16;
    vec k0, k1, q0, q1, rest0, rest1, hit0, hit1, r0, r1, c0, c1, v0, v1, m0, m1;
    vec sum, d0, d1, p0, p1, index, t[DST_MAX_PROB_LENGTH / 2];
    channel_t *ch;
    int n = length, i, level;

    if (ac) {
        k0 = OP(shuffle_epi8)(quantise, OP(srli_epi16)(c->range[0], 7));
        k1 = OP(shuffle_epi8)(quantise, OP(srli_epi16)(c->range[1], 7));
        q0 = OP(maddubs_epi16)(in->prob[0], k0);
        q1 = OP(maddubs_epi16)(in->prob[1], k1);
        PIN(q0);
        PIN(q1);
    }
    if (pr) {
        const vec two = OP(set1_epi8)(2);

        ch = pr;
        sum = AT(fir, pr_i);
        if (pr_i == 3)
            sum = ADD8(sum, AND(ch->diff8[2], AT(bit8, 0)));
        d0 = OP(maddubs_epi16)(OP(unpacklo_epi8)(sum, two), ch->unbias[0]);
        d1 = OP(maddubs_epi16)(OP(unpackhi_epi8)(sum, two), ch->unbias[1]);
        d0 = ADD16(d0, ch->slope[0]);
        d1 = ADD16(d1, ch->slope[1]);
        if (shape.wide) {
            UNROLL(4)
            for (i = 0; i < EXTRA_TAPS; i++) {
                d0 = ADD16(d0, AND(ch->extra_tap[i][0], BIT16(0, pr_i - 3 - i)));
                d1 = ADD16(d1, AND(ch->extra_tap[i][1], BIT16(1, pr_i - 3 - i)));
            }
        }
        d0 = ADD16(d0, AND(ch->tap1[0], BIT16(0, pr_i - 2)));
        d1 = ADD16(d1, AND(ch->tap1[1], BIT16(1, pr_i - 2)));
        d0 = ADD16(d0, AND(ch->tap0[0], bits_valid ? bits[0] : BIT16(0, pr_i - 1)));
        d1 = ADD16(d1, AND(ch->tap0[1], bits_valid ? bits[1] : BIT16(1, pr_i - 1)));
        ch->slope[0] = d0;
        ch->slope[1] = d1;
        PIN(d0);
        PIN(d1);
    }
    if (ac) {
        rest0 = SUB16(c->range[0], q0);
        rest1 = SUB16(c->range[1], q1);
        hit0 = OP(cmpgt_epi16)(rest0, c->code[0]);
        hit1 = OP(cmpgt_epi16)(rest1, c->code[1]);
        PIN(hit0);
        PIN(hit1);
    }
    if (pr) {
        p0 = ADD16(ch->pred[0], d0);
        p1 = ADD16(ch->pred[1], d1);
        ch->pred[0] = p0;
        ch->pred[1] = p1;
        PIN(p0);
        PIN(p1);
    }
    if (ac) {
        r0 = OP(blendv_epi8)(q0, rest0, hit0);
        r1 = OP(blendv_epi8)(q1, rest1, hit1);
        c0 = SUB16(c->code[0], ANDNOT(hit0, rest0));
        c1 = SUB16(c->code[1], ANDNOT(hit1, rest1));
        v0 = XOR(in->sign[0], hit0);
        v1 = XOR(in->sign[1], hit1);
        ch = ac;
        BIT16(0, ac_i) = v0;
        BIT16(1, ac_i) = v1;
        bits[0] = v0;
        bits[1] = v1;
        PIN(r0);
        PIN(r1);
    }
    if (pr) {
        next->sign[0] = OP(srai_epi16)(p0, 15);
        next->sign[1] = OP(srai_epi16)(p1, 15);
        if (scaled) {
            /* saturation is harmless: it lands beyond the last entry */
            index = OP(min_epu8)(OP(abs_epi8)(OP(packs_epi16)(p0, p1)),
                                 OP(set1_epi8)((char)((length - 1) * 8 + 7)));
        } else {
            index = OP(packus_epi16)(OP(srli_epi16)(OP(abs_epi16)(p0), 3),
                                     OP(srli_epi16)(OP(abs_epi16)(p1), 3));
            index = OP(min_epu8)(index, OP(set1_epi8)((char)(length - 1)));
        }
        PIN(index);
    }
    if (ac) {
        vec *out, packed;

        m0 = OP(adds_epu8)(OP(srli_epi16)(r0, 4), only_below_256);
        m1 = OP(adds_epu8)(OP(srli_epi16)(r1, 4), only_below_256);
        m0 = OR(OP(shuffle_epi8)(norm_hi, OP(srli_epi16)(r0, 8)), OP(shuffle_epi8)(norm_lo, m0));
        m1 = OR(OP(shuffle_epi8)(norm_hi, OP(srli_epi16)(r1, 8)), OP(shuffle_epi8)(norm_lo, m1));
        m0 = SUB16(m0, ones);
        m1 = SUB16(m1, ones);
        PIN(m0);
        PIN(m1);

        ch = ac;
        packed = OP(packs_epi16)(v0, v1);
        AT(bit8, ac_i) = packed;
        out = (vec *)((char *)ch->out + ((offset >> 3) & ~(intptr_t)(sizeof(vec) - 1)));
        *out = OP(sub_epi8)(ADD8(*out, *out), packed);
    }
    if (pr) {
        vec bit = index_bit(index, 0, scaled);

        ch = pr;
        UNROLL(32)
        for (i = 0; i < n / 2; i++)
            t[i] = OP(blendv_epi8)(ch->prob[2 * i], ch->prob[2 * i + 1], bit);
        if (n & 1)
            t[n / 2] = ch->prob[n - 1];
        n = (n + 1) / 2;
        PIN(t[0]);
    }
    if (ac) {
        c->range[0] = MUL16(r0, m0);
        c->range[1] = MUL16(r1, m1);
        c->code[0] = OR(MUL16(c0, m0), MULHI16(c->win1[0], m0));
        c->code[1] = OR(MUL16(c1, m1), MULHI16(c->win1[1], m1));
        PIN(c->range[0]);
        PIN(c->range[1]);
    }
    if (pr) {
        UNROLL(6)
        for (level = 1; level < 6; level++) {
            vec bit;

            if (n == 1)
                break;
            bit = index_bit(index, level, scaled);
            UNROLL(32)
            for (i = 0; i < n / 2; i++)
                t[i] = OP(blendv_epi8)(t[2 * i], t[2 * i + 1], bit);
            if (n & 1)
                t[n / 2] = t[n - 1];
            n = (n + 1) / 2;
        }
        next->prob[0] = OP(unpacklo_epi8)(t[0], ZERO);
        next->prob[1] = OP(unpackhi_epi8)(t[0], ZERO);
        if (shape.start) {
            const vec now = OP(set1_epi16)((short)(time + pr_i));
            const vec even = OP(set1_epi16)(128);

            next->prob[0] = OP(blendv_epi8)(next->prob[0], even, OP(cmpgt_epi16)(ch->half_length[0], now));
            next->prob[1] = OP(blendv_epi8)(next->prob[1], even, OP(cmpgt_epi16)(ch->half_length[1], now));
        }
    }
    if (ac) {
        c->win1[0] = MUL16(c->win1[0], m0);
        c->win1[1] = MUL16(c->win1[1], m1);
        if (window == WINDOW_FIRST) {
            carry[0] = m0;
            carry[1] = m1;
        } else {
            vec w0 = c->win0[0], w1 = c->win0[1];

            if (window == WINDOW_SECOND) {
                m0 = MUL16(m0, carry[0]);
                m1 = MUL16(m1, carry[1]);
            }
            c->win1[0] = OR(c->win1[0], MULHI16(w0, m0));
            c->win1[1] = OR(c->win1[1], MULHI16(w1, m1));
            c->win0[0] = MUL16(w0, m0);
            c->win0[1] = MUL16(w1, m1);
            /* win0 holds the marker while at least 16 bits remain; a phase
             * consumes at most 8 */
            UNROLL(2)
            for (i = 0; i < 2; i++) {
                if (unlikely(OP(movemask_epi8)(OP(cmpeq_epi16)(c->win0[i], ZERO)))) {
                    vec hi = c->win1[i], lo = c->win0[i], prev = i ? w1 : w0;

                    refill(s, i, &hi, &lo, &prev);
                    c->win1[i] = hi;
                    c->win0[i] = lo;
                }
            }
        }
    }
}

/** Decode STEP samples of every channel. */
static sa_always_inline void kernel(dst_lanes_t *s, channel_t *end, intptr_t offset,
                                    int time, const shape_t shape)
{
    channel_t *first = s->channel, *ch;
    prediction_t a, b;
    vec carry[2], bits[2];
    coder_t c;
    int i;

    UNROLL(2)
    for (i = 0; i < 2; i++) {
        c.range[i] = s->range[i];
        c.code[i] = s->code[i];
        c.win1[i] = s->win1[i];
        c.win0[i] = s->win0[i];
    }

    phase(s, &c, shape, offset, time, 0, NULL, 0, NULL, first, 0, &a, carry, bits, 0);
    UNROLL(4)
    for (i = 0; i < STEP; i++) {
        int more = i + 1 < STEP;

        if (shape.stereo) {
            phase(s, &c, shape, offset, time, WINDOW_FIRST, first, i, &a,
                  first + 1, i, &b, carry, bits, i > 0);
            phase(s, &c, shape, offset, time, WINDOW_SECOND, first + 1, i, &b,
                  more ? first : NULL, i + 1, &a, carry, bits, 1);
        } else {
            ch = first;
            do {
                phase(s, &c, shape, offset, time, WINDOW_EACH, ch, i, &a,
                      ch + 1, i, &b, carry, bits, 0);
                a = b;
            } while (++ch != end - 1);
            phase(s, &c, shape, offset, time, WINDOW_EACH, ch, i, &a,
                  more ? first : NULL, i + 1, &b, carry, bits, 0);
            a = b;
        }
    }

    UNROLL(2)
    for (i = 0; i < 2; i++) {
        s->range[i] = c.range[i];
        s->code[i] = c.code[i];
        s->win1[i] = c.win1[i];
        s->win0[i] = c.win0[i];
    }
}

typedef void (*kernel_fn)(dst_lanes_t *s, channel_t *end, intptr_t offset, int time);

#define KERNEL(name, length, wide, start, stereo)                                        \
    static sa_noinline void name(dst_lanes_t *s, channel_t *end, intptr_t offset, int time) \
    {                                                                                    \
        const shape_t shape = { length, wide, start, stereo };                           \
        kernel(s, end, offset, time, shape);                                             \
    }
#define KERNELS(n)                       \
    KERNEL(kernel_stereo_##n, n, 0, 0, 1) \
    KERNEL(kernel_multi_##n, n, 0, 0, 0)  \
    KERNEL(kernel_wide_##n, n, 1, 0, 0)

KERNELS(2) KERNELS(3) KERNELS(4) KERNELS(5) KERNELS(6) KERNELS(7) KERNELS(8)
KERNELS(12) KERNELS(16) KERNELS(24) KERNELS(64)
KERNEL(kernel_start, 64, 1, 1, 0)

#define KERNEL_ENTRY(n) { n, kernel_stereo_##n, kernel_multi_##n, kernel_wide_##n }

static const struct {
    int prob_length;
    kernel_fn stereo, multi, wide;
} kernels[] = {
    KERNEL_ENTRY(2), KERNEL_ENTRY(3), KERNEL_ENTRY(4), KERNEL_ENTRY(5),
    KERNEL_ENTRY(6), KERNEL_ENTRY(7), KERNEL_ENTRY(8), KERNEL_ENTRY(12),
    KERNEL_ENTRY(16), KERNEL_ENTRY(24), KERNEL_ENTRY(64),
};

/*============================================================================
 * Byte FIR, inside a block
 *============================================================================*/

#define LOAD_BITS(p)                                                        \
    const vec b0 = (p)[0], b1 = (p)[1], b2 = (p)[2], b3 = (p)[3],           \
              b4 = (p)[4], b5 = (p)[5], b6 = (p)[6], b7 = (p)[7]

static sa_always_inline void push_8bits(vec *fir, const vec *bit8, const vec *diff8, int count)
{
    LOAD_BITS(bit8);
    int i;

    for (i = 0; i < count; i++) {
        const vec *d = diff8 + i;
        vec f = fir[i];

        f = ADD8(f, AND(b7, d[0]));
        f = ADD8(f, AND(b6, d[1]));
        f = ADD8(f, AND(b5, d[2]));
        f = ADD8(f, AND(b4, d[3]));
        f = ADD8(f, AND(b3, d[4]));
        f = ADD8(f, AND(b2, d[5]));
        f = ADD8(f, AND(b1, d[6]));
        f = ADD8(f, AND(b0, d[7]));
        fir[i] = f;
    }
}

/** Bits [at, at + 4) onto samples [at + 4, at + 8). */
static sa_noinline void push_4(channel_t *ch, channel_t *end, int at)
{
    do {
        const vec b0 = ch->bit8[at], b1 = ch->bit8[at + 1];
        const vec b2 = ch->bit8[at + 2], b3 = ch->bit8[at + 3];
        const vec *d = ch->diff8;
        vec *f = ch->fir + at + 4;

        f[0] = ADD8(ADD8(f[0], AND(b1, d[2])), AND(b0, d[3]));
        f[1] = ADD8(ADD8(f[1], AND(b2, d[2])), ADD8(AND(b1, d[3]), AND(b0, d[4])));
        f[2] = ADD8(ADD8(ADD8(f[2], AND(b3, d[2])), AND(b2, d[3])),
                    ADD8(AND(b1, d[4]), AND(b0, d[5])));
        f[3] = ADD8(ADD8(ADD8(f[3], AND(b3, d[3])), AND(b2, d[4])),
                    ADD8(AND(b1, d[5]), AND(b0, d[6])));
    } while (++ch != end);
}

/** Bits [at, at + 8) onto samples [at + 8, at + 16). */
static sa_noinline void push_8(channel_t *ch, channel_t *end, int at)
{
    do {
        push_8bits(ch->fir + at + 8, ch->bit8 + at, ch->diff8, 8);
    } while (++ch != end);
}

/** Bits [0, 16) onto samples [16, 32). */
static sa_noinline void push_16(channel_t *ch, channel_t *end)
{
    do {
        push_8bits(ch->fir + 16, ch->bit8 + 8, ch->diff8, 16);
        push_8bits(ch->fir + 16, ch->bit8, ch->diff8 + 8, 16);
    } while (++ch != end);
}

/*============================================================================
 * Byte FIR, across blocks
 *============================================================================*/

/** Transpose a 16x16 byte matrix in each 128-bit part. */
static sa_always_inline void transpose16(vec *r)
{
    vec t[16];
    int pass, i;

    UNROLL(2)
    for (pass = 0; pass < 2; pass++) {
        UNROLL(8)
        for (i = 0; i < 8; i++) {
            t[2 * i] = OP(unpacklo_epi8)(r[i], r[i + 8]);
            t[2 * i + 1] = OP(unpackhi_epi8)(r[i], r[i + 8]);
        }
        UNROLL(8)
        for (i = 0; i < 8; i++) {
            r[2 * i] = OP(unpacklo_epi8)(t[i], t[i + 8]);
            r[2 * i + 1] = OP(unpackhi_epi8)(t[i], t[i + 8]);
        }
    }
}

/** Spread the sums of the coming block from per-lane to per-sample order. */
static sa_noinline void load_block(dst_lanes_t *s, int channels)
{
    int c, part, i;

    for (c = 0; c < channels; c++) {
        for (part = 0; part < BLOCK / 16; part++) {
            vec *fir = s->channel[c].fir + 16 * part, r[16];

            UNROLL(16)
            for (i = 0; i < 16; i++) {
                const __m128i lo = *(const __m128i *)(s->future[i][c] + 16 * part);
#if VECTOR_BITS == 256
                const __m128i hi = *(const __m128i *)(s->future[i + 16][c] + 16 * part);

                r[i] = _mm256_inserti128_si256(_mm256_castsi128_si256(lo), hi, 1);
#else
                r[i] = lo;
#endif
            }
            transpose16(r);
            UNROLL(16)
            for (i = 0; i < 16; i++)
                fir[i] = r[i];
        }
    }
}

static sa_always_inline void store_row_offsets(uint16_t *dst, vec nibbles)
{
    const vec row = OP(set1_epi16)(ROW);

#if VECTOR_BITS == 256
    ((vec *)dst)[0] = MUL16(_mm256_cvtepu8_epi16(_mm256_castsi256_si128(nibbles)), row);
    ((vec *)dst)[1] = MUL16(_mm256_cvtepu8_epi16(_mm256_extracti128_si256(nibbles, 1)), row);
#else
    ((vec *)dst)[0] = MUL16(OP(unpacklo_epi8)(nibbles, ZERO), row);
    ((vec *)dst)[1] = MUL16(OP(unpackhi_epi8)(nibbles, ZERO), row);
#endif
}

/** Add the bits of the finished block to every later sample they reach. */
static sa_always_inline void fir_lane(const uint8_t *rows, uint8_t *future, uint8_t bias,
                                      uint16_t (*offset)[2][LANES], int lane)
{
    /* A nibble whose newest bit is `age` samples old reads its row from `age` */
#define AGE(byte, high) ((BLOCK / 8 - 1 - (byte)) * 8 + (high) * 4)
#define ROW_POINTER(byte, high) \
    const uint8_t *r##byte##high = rows + offset[byte][high][lane] + AGE(byte, high)
#define ADD_ROW(byte, high) \
    if (at + AGE(byte, high) <= LAST_TAP) x = ADD8(x, LOADU(r##byte##high + at))
    ROW_POINTER(3, 0);
    ROW_POINTER(3, 1);
    ROW_POINTER(2, 0);
    ROW_POINTER(2, 1);
    ROW_POINTER(1, 0);
    ROW_POINTER(1, 1);
    ROW_POINTER(0, 0);
    ROW_POINTER(0, 1);
    int at;

    UNROLL(10)
    for (at = 0; at < ROW; at += (int)sizeof(vec)) {
        vec x = at + BLOCK < ROW ? *(const vec *)(future + at + BLOCK)
                                 : OP(set1_epi8)((char)bias);

        ADD_ROW(3, 0);
        ADD_ROW(3, 1);
        ADD_ROW(2, 0);
        ADD_ROW(2, 1);
        ADD_ROW(1, 0);
        ADD_ROW(1, 1);
        ADD_ROW(0, 0);
        ADD_ROW(0, 1);
        *(vec *)(future + at) = x;
    }
#undef ADD_ROW
#undef ROW_POINTER
#undef AGE
}

/* Channels usually share a filter, so visiting them lane by lane keeps the
 * table in the L1 cache. */
static sa_noinline void fir_blocks(dst_lanes_t *s, int channels)
{
    const vec low = OP(set1_epi8)(15);
    int lane, c, i;

    for (c = 0; c < channels; c++) {
        for (i = 0; i < BLOCK / 8; i++) {
            const vec x = s->channel[c].out[i];

            store_row_offsets(s->row_offset[c][i][0], AND(x, low));
            store_row_offsets(s->row_offset[c][i][1], AND(OP(srli_epi16)(x, 4), low));
        }
    }
    for (lane = 0; lane < LANES; lane++)
        for (c = 0; c < channels; c++)
            fir_lane(s->rows[lane][c], s->future[lane][c], s->bias[lane][c],
                     s->row_offset[c], lane);
}

/*============================================================================
 * Output
 *============================================================================*/

/** Write the 64 samples of two blocks to the interleaved frame buffers. */
static sa_noinline void store_output(const dst_lanes_t *s, int channels,
                                     uint8_t *const outputs[LANES], int byte)
{
    ALIGNED(32) uint8_t bytes[DST_MAX_CHANNELS][LANES][8];
    int c, i, part, lane;

    for (c = 0; c < channels; c++) {
        const vec *x = s->channel[c].out_pair;
        vec a[8], b[8], r[8];

        for (i = 0; i < 4; i++) {
            a[2 * i] = OP(unpacklo_epi8)(x[i], x[i + 4]);
            a[2 * i + 1] = OP(unpackhi_epi8)(x[i], x[i + 4]);
        }
        for (i = 0; i < 4; i++) {
            b[2 * i] = OP(unpacklo_epi8)(a[i], a[i + 4]);
            b[2 * i + 1] = OP(unpackhi_epi8)(a[i], a[i + 4]);
        }
        for (i = 0; i < 4; i++) {
            r[2 * i] = OP(unpacklo_epi8)(b[i], b[i + 4]);
            r[2 * i + 1] = OP(unpackhi_epi8)(b[i], b[i + 4]);
        }
        for (i = 0; i < 8; i++)
            for (part = 0; part < LANES / 16; part++)
                _mm_store_si128((__m128i *)bytes[c][16 * part + 2 * i],
                                ((const __m128i *)&r[i])[part]);
    }

    for (lane = 0; lane < LANES; lane++) {
        uint8_t *out = outputs[lane] + byte * channels;

        if (channels == 2) {
            _mm_storeu_si128((__m128i *)out,
                             _mm_unpacklo_epi8(_mm_loadl_epi64((const __m128i *)bytes[0][lane]),
                                               _mm_loadl_epi64((const __m128i *)bytes[1][lane])));
        } else {
            for (c = 0; c < channels; c++)
                for (i = 0; i < 8; i++)
                    out[i * channels + c] = bytes[c][lane][i];
        }
    }
}

/*============================================================================
 * Setup
 *============================================================================*/

/** Start the arithmetic decoder, including the leading bit that is discarded. */
static void setup_coder(dst_lanes_t *s, int lane, const dst_frame_t *frame)
{
    int half = HALF_OF(lane), element = ELEMENT_OF(lane);
    int slot = half * HALF_LANES + element;
    const uint8_t *data = frame->data;
    uint32_t pos = frame->header.code_position, end = (uint32_t)frame->size * 8, window;
    unsigned range = 4095, code, q, rest, first = frame->header.filters.coeff[0][0] & 127, prob = 0;
    int i, shift;

    /* Encoders drop trailing zeros; all bits past the end are zero */
    if (pos > end)
        pos = end;
#define PEEK32(p) ((uint32_t)((read_be64(data + ((p) >> 3)) << ((p) & 7)) >> 32))
    code = PEEK32(pos) >> 20;
    pos += 12;

    for (i = 0; i < 7; i++)
        prob |= ((first >> i) & 1) << (6 - i);
    q = 15 * (prob + 1);
    rest = range - q;
    if (code < rest) {
        range = rest;
    } else {
        range = q;
        code -= rest;
    }
    if (range < 2048) {
        shift = (int)leading_zeros32(range) - 20;
        range <<= shift;
        code = code << shift | PEEK32(pos) >> (32 - shift);
        pos += shift;
    }

    if (pos > end)
        pos = end;
    window = PEEK32(pos) | 1;
#undef PEEK32
    SET16(s->range[half], element, range);
    SET16(s->code[half], element, code);
    SET16(s->win1[half], element, window >> 16);
    SET16(s->win0[half], element, window);
    s->position[slot] = pos + 31;
    s->end[slot] = end;
    s->input[slot] = data;
}

/** rows[n][j]: contribution of 4 bits n (bit 0 newest) to the sample that sees
 *  the newest of them at tap j. */
static void build_rows(uint8_t rows[16][ROW], const uint8_t taps[ROW + 32])
{
    int at, n, i;

    for (at = 0; at < ROW; at += (int)sizeof(vec)) {
        vec tap[4];

        for (i = 0; i < 4; i++)
            tap[i] = LOADU(taps + at + i);
        *(vec *)(rows[0] + at) = ZERO;
        for (n = 1; n < 16; n++)
            *(vec *)(rows[n] + at) = ADD8(*(vec *)(rows[n & (n - 1)] + at),
                                          tap[trailing_zeros32(n)]);
    }
}

static void setup_channel(dst_lanes_t *s, int lane, int c, const dst_frame_t *frame,
                          const int16_t *diff)
{
    channel_t *ch = &s->channel[c];
    int filter = (int)frame->header.filter_map[c], table = (int)frame->header.prob_map[c];
    int half = HALF_OF(lane), element = ELEMENT_OF(lane);
    int first_tap = s->wide ? DST_LANES_WIDE_TAPS : DST_LANES_NARROW_TAPS;
    uint8_t taps[ROW + 32] = { 0 }, odd[ROW + 2] = { 0 };
    int bias = 0, pred = 0, owner, i;

    for (i = first_tap; i < DST_LANES_DIFF_LENGTH; i++) {
        taps[i] = (uint8_t)diff[i];
        if (diff[i] < 0)
            bias -= diff[i];
    }

    for (owner = 0; owner < c; owner++)
        if ((int)frame->header.filter_map[owner] == filter)
            break;
    s->rows[lane][c] = s->table[owner][lane][0];
    if (owner == c)
        build_rows(s->table[c][lane], taps);

    /* The bits before the frame alternate, the newest being 0 */
    for (i = 0; i < (int)frame->header.filters.length[filter]; i++)
        pred += (i & 1) ? frame->header.filters.coeff[filter][i] : -frame->header.filters.coeff[filter][i];
    for (i = ROW - 1; i >= 0; i--)
        odd[i] = (uint8_t)(taps[i + 1] + odd[i + 2]);
    for (i = 0; i < ROW; i++)
        s->future[lane][c][i] = (uint8_t)(odd[i] + bias);
    for (i = 0; i < HISTORY; i++)
        SET16(ch->bit16[half][i], element, (i & 1) ? 0 : -1);
    SET16(ch->pred[half], element, -pred);
    SET16(ch->slope[half], element, -2 * pred);

    SET16(ch->tap0[half], element, 2 * diff[0]);
    SET16(ch->tap1[half], element, 2 * diff[1]);
    for (i = 0; i < EXTRA_TAPS; i++)
        SET16(ch->extra_tap[i][half], element, s->wide ? 2 * diff[2 + i] : 0);
    for (i = 0; i < BLOCK; i++)
        SET8(ch->diff8[i], lane, taps[i]);
    SET8(ch->unbias[half], 2 * element, 2);
    SET8(ch->unbias[half], 2 * element + 1, -bias);
    s->bias[lane][c] = (uint8_t)bias;

    SET16(ch->half_length[half], element,
          frame->header.half_prob[c] ? (int)frame->header.filters.length[filter] : 0);
    for (i = 0; i < DST_MAX_PROB_LENGTH; i++) {
        int last = (int)frame->header.probs.length[table] - 1;

        SET8(ch->prob[i], lane, frame->header.probs.coeff[table][i < last ? i : last]);
    }
}

/*============================================================================
 * Entry points
 *============================================================================*/

static void lanes_decode(dst_lanes_t *s, int channels, int samples,
                         const dst_frame_t *const frames[], uint8_t *const outputs[])
{
    const intptr_t step = STEP * sizeof(vec);
    channel_t *end = s->channel + channels, *ch;
    int16_t diff[LANES][DST_MAX_ELEMENTS][DST_LANES_DIFF_LENGTH];
    int longest = 1, lane, i, t;
    kernel_fn run;

    s->wide = 0;
    for (lane = 0; lane < LANES; lane++) {
        const dst_frame_t *frame = frames[lane];

        for (i = 0; i < (int)frame->header.filters.elements; i++) {
            dst_lanes_second_difference(frame, i, diff[lane][i]);
            if (!dst_lanes_tail_fits(diff[lane][i], DST_LANES_NARROW_TAPS))
                s->wide = 1;
        }
        for (i = 0; i < (int)frame->header.probs.elements; i++)
            if ((int)frame->header.probs.length[i] > longest)
                longest = (int)frame->header.probs.length[i];
    }
    for (lane = 0; lane < LANES; lane++) {
        setup_coder(s, lane, frames[lane]);
        for (i = 0; i < channels; i++)
            setup_channel(s, lane, i, frames[lane], diff[lane][frames[lane]->header.filter_map[i]]);
    }

    for (i = 0; kernels[i].prob_length < longest; i++)
        ;
    run = s->wide ? kernels[i].wide : channels == 2 ? kernels[i].stereo : kernels[i].multi;

    for (t = 0; t < samples; t += BLOCK) {
        kernel_fn f = t < DST_MAX_FILTER_LENGTH ? kernel_start : run;
        int at;

        load_block(s, channels);
        for (at = 0; at < BLOCK; at += 16) {
            const intptr_t offset = at * (intptr_t)sizeof(vec);

            f(s, end, offset, t + at);
            push_4(s->channel, end, at);
            f(s, end, offset + step, t + at + 4);
            push_8(s->channel, end, at);
            f(s, end, offset + 2 * step, t + at + 8);
            push_4(s->channel, end, at + 8);
            f(s, end, offset + 3 * step, t + at + 12);
            if (at == 0)
                push_16(s->channel, end);
        }
        for (ch = s->channel; ch != end; ch++) {
            for (i = 0; i < HISTORY; i++) {
                ch->bit16[0][i] = ch->bit16[0][i + BLOCK];
                ch->bit16[1][i] = ch->bit16[1][i + BLOCK];
            }
            for (i = 0; i < BLOCK / 8; i++)
                ch->out_pair[(t & BLOCK) / 8 + i] = ch->out[i];
        }
        if (t & BLOCK)
            store_output(s, channels, outputs, (t - BLOCK) / 8);
        fir_blocks(s, channels);
    }
}

static dst_lanes_t *lanes_create(void)
{
    const uintptr_t page = 4096;
    void *allocation = sa_calloc(1, sizeof(dst_lanes_t) + page);
    dst_lanes_t *s;

    if (!allocation)
        return NULL;
    s = (dst_lanes_t *)(((uintptr_t)allocation + page - 1) & ~(page - 1));
    s->allocation = allocation;
    return s;
}

static void lanes_destroy(dst_lanes_t *s)
{
    if (s)
        sa_free(s->allocation);
}

const dst_lanes_impl_t IMPL_NAME = {
    LANES, lanes_create, lanes_destroy, lanes_decode
};
