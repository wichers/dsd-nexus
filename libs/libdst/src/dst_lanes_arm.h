/**
 * @file dst_lanes_arm.h
 * @brief NEON vector operations for the lane decoder, 64-bit and 32-bit ARM
 *
 * The operations are documented in dst_lanes_template.h.
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#include <arm_neon.h>

typedef uint8x16_t vec;
#define LANES 16

#define U16(x) vreinterpretq_u16_u8(x)
#define S16(x) vreinterpretq_s16_u8(x)
#define S8(x) vreinterpretq_s8_u8(x)
#define FROM_U16(x) vreinterpretq_u8_u16(x)
#define FROM_S16(x) vreinterpretq_u8_s16(x)

/* Pins the statement order of phase(): in-order cores depend on it */
#if defined(__GNUC__)
#define PIN(v) __asm__("" : "+w"(v))
#else
#define PIN(v) ((void)0)
#endif

#define ZERO vdupq_n_u8(0)
#define SPLAT8(x) vdupq_n_u8((uint8_t)(x))
#define SPLAT16(x) FROM_U16(vdupq_n_u16((uint16_t)(x)))
#define LOADU(p) vld1q_u8((const uint8_t *)(p))
#define AND vandq_u8
#define ANDNOT(a, b) vbicq_u8(b, a)
#define OR vorrq_u8
#define XOR veorq_u8
#define ADD8 vaddq_u8
#define SUB8 vsubq_u8
#define ADD16(a, b) FROM_U16(vaddq_u16(U16(a), U16(b)))
#define SUB16(a, b) FROM_U16(vsubq_u16(U16(a), U16(b)))
#define MUL16(a, b) FROM_U16(vmulq_u16(U16(a), U16(b)))
#define SHR16(x, n) FROM_U16(vshrq_n_u16(U16(x), n))
#define SIGN16(x) FROM_S16(vshrq_n_s16(S16(x), 15))
#define GT16(a, b) FROM_U16(vcgtq_s16(S16(a), S16(b)))
#define BLEND8(no, yes, mask) vbslq_u8(mask, yes, no)
#define WIDEN_LO(x) FROM_U16(vmovl_u8(vget_low_u8(x)))
#define WIDEN_HI(x) FROM_U16(vmovl_u8(vget_high_u8(x)))
#define PACK_MASKS(a, b) vcombine_u8(vmovn_u16(U16(a)), vmovn_u16(U16(b)))
#define ANY_ZERO16(x) \
    (vget_lane_u64(vreinterpret_u64_u8(vmovn_u16(vceqq_u16(U16(x), vdupq_n_u16(0)))), 0) != 0)

#if defined(__aarch64__) || defined(_M_ARM64)
#define LO8 vzip1q_u8
#define HI8 vzip2q_u8
#else
#define LO8(a, b) (vzipq_u8(a, b).val[0])
#define HI8(a, b) (vzipq_u8(a, b).val[1])
#endif

typedef struct {
    vec index_max;      /* largest result of table_index() */
} constants_t;

/** Whether an index into a table of this length is scaled by 8. */
#define SCALED(length) ((length) <= 16)

static void set_constants(constants_t *k, int length)
{
    k->index_max = SPLAT8(length * (SCALED(length) ? 8 : 1) - 1);
}

/*============================================================================
 * Prediction
 *============================================================================*/

#define UNBIAS(bias) (-2 * (bias))
#define DOUBLE_LO(k, sum, unbias) ADD16(FROM_U16(vshll_n_u8(vget_low_u8(sum), 1)), unbias)
#define DOUBLE_HI(k, sum, unbias) ADD16(FROM_U16(vshll_n_u8(vget_high_u8(sum), 1)), unbias)

static sa_always_inline vec table_index(const constants_t *k, vec p0, vec p1, int scaled)
{
    if (scaled) {
        /* saturation is harmless: it lands beyond the last entry */
        const int8x16_t p = vcombine_s8(vqmovn_s16(S16(p0)), vqmovn_s16(S16(p1)));

        return vminq_u8(vreinterpretq_u8_s8(vabsq_s8(p)), k->index_max);
    }
    return vminq_u8(vcombine_u8(vqshrn_n_u16(vreinterpretq_u16_s16(vabsq_s16(S16(p0))), 3),
                                vqshrn_n_u16(vreinterpretq_u16_s16(vabsq_s16(S16(p1))), 3)),
                    k->index_max);
}

#define LOOKUP_XOR_FORM 0
#define LOOKUP8 BLEND8

static sa_always_inline vec index_bit(const constants_t *k, vec index, int bit, int length, int scaled)
{
    (void)k;
    (void)length;
    return vtstq_u8(index, SPLAT8(1 << (bit + (scaled ? 3 : 0))));
}

/*============================================================================
 * Arithmetic decoding
 *============================================================================*/

static sa_always_inline vec interval(const constants_t *k, vec range, vec prob)
{
    (void)k;
    return MUL16(prob, OR(SHR16(range, 8), AND(SHR16(range, 7), SPLAT16(1))));
}

#define SHIFT_UP(x, count) FROM_U16(vshlq_u16(U16(x), S16(count)))
#define SHIFT_IN SHIFT_UP       /* with the negative counts in `in` */

static sa_always_inline void shift_counts(const constants_t *k, vec r0, vec r1, vec up[2], vec in[2])
{
    (void)k;
    up[0] = SUB16(FROM_U16(vclzq_u16(U16(r0))), SPLAT16(4));
    up[1] = SUB16(FROM_U16(vclzq_u16(U16(r1))), SPLAT16(4));
    in[0] = SUB16(up[0], SPLAT16(16));
    in[1] = SUB16(up[1], SPLAT16(16));
}

static sa_always_inline void join_shifts(vec up[2], vec in[2], const vec first[2])
{
    up[0] = ADD16(up[0], first[0]);
    up[1] = ADD16(up[1], first[1]);
    in[0] = ADD16(in[0], first[0]);
    in[1] = ADD16(in[1], first[1]);
}

static sa_always_inline void split_words(const uint64_t w[LANES / 4], vec *high, vec *low)
{
    const uint32x4_t a = vreinterpretq_u32_u64(vld1q_u64(w));
    const uint32x4_t b = vreinterpretq_u32_u64(vld1q_u64(w + 2));

    *high = FROM_U16(vcombine_u16(vshrn_n_u32(a, 16), vshrn_n_u32(b, 16)));
    *low = FROM_U16(vcombine_u16(vmovn_u32(a), vmovn_u32(b)));
}

/*============================================================================
 * Data layout
 *============================================================================*/

typedef vec part_t;
#define PART_LOADU LOADU
#define PART_ADD8 ADD8

#define LOAD_PARTS(p, stride) LOADU(p)
#define LOAD_ROW LOADU
#define SKIP4(x, y) vextq_u8(x, y, 4)
#define WIDEN_FIRST WIDEN_LO
#define WIDEN_LAST WIDEN_HI

static sa_always_inline void store_interleaved(uint8_t *out, const uint8_t *a, const uint8_t *b)
{
    const uint8x8x2_t ab = { { vld1_u8(a), vld1_u8(b) } };

    vst2_u8(out, ab);
}
