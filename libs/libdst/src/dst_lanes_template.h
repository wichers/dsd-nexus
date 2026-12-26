/**
 * @file dst_lanes_template.h
 * @brief Lane decoder body, instantiated per vector width
 *
 * The includer defines IMPL_NAME and includes a header with the vector type,
 * LANES and the operations below; the algorithm itself is the same everywhere.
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
 *  - bits before the current 16-sample part: per lane, by adding one table row
 *    per 4 bits to the predictions of the samples that follow (fir_*);
 *  - bits inside the part: across lanes, by masked adds (push_*);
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

/* Vector operations
 * -----------------
 * constants_t holds what they need for the tables of one kernel, filled by
 * set_constants(). Read from memory, constants do not take up registers.
 * Suffixes 8 and 16 give the element size. Masks are all ones or all zeros.
 *  LO8, HI8            interleave the low/high bytes of two vectors
 *  WIDEN_LO, WIDEN_HI  zero-extend the bytes LO8/HI8 would take
 *  PACK_MASKS          inverse of WIDEN_LO/HI for masks
 *  BLEND8(no, yes, m)  select by mask, or by the result of index_bit()
 *  DOUBLE_LO/HI        2 * (byte - bias) for the bytes of WIDEN_LO/HI, given
 *                      a vector of UNBIAS(bias)
 *  table_index         min(|p| >> 3, length - 1) per lane; `scaled` leaves the
 *                      index in bits 3 and up, for tables of up to 16 entries
 *  index_bit           one bit of such an index, as a selector for LOOKUP8
 *  LOOKUP8(e, o, b)    one node of a table lookup: the table is reduced by a
 *                      factor of two per index bit, lowest bit first. If
 *                      LOOKUP_XOR_FORM, entry i of the table is the exclusive or
 *                      of the stored entries whose index is a subset of the bits
 *                      of i, which makes a node e ^ (o & b).
 *  interval            range of the less likely symbol
 *  shift_counts        counts that bring ranges back to 12 bits, in whatever
 *                      form SHIFT_UP and SHIFT_IN take: x << n, x >> (16 - n)
 *  join_shifts         adds the counts of two consecutive shifts
 *  split_words         high and low halves of the 32-bit words of one half
 *  LOAD_PARTS          16 bytes of lane l and, in 256 bits, of lane l + 16
 *  part_t, PART_*      a vector of 16 bytes and its operations
 *  LOAD_ROW            load from a multiple of 16
 *  SKIP4(x, y)         x without its first 4 bytes, followed by the first 4 of y
 *  WIDEN_FIRST/LAST    zero-extend the first/last LANES / 2 lanes in order
 */

#define HALF_LANES (LANES / 2)
#define BLOCK 64                /* samples between two fir_far() */
#define PART 16                 /* samples between two fir_near() */
#define STEP 4                  /* samples per kernel call */
#define ROW 160                 /* bytes per table row */
#define LAST_TAP (DST_MAX_FILTER_LENGTH + 1)
#define EXTRA_TAPS (DST_LANES_WIDE_TAPS - DST_LANES_NARROW_TAPS)
#define HISTORY DST_LANES_WIDE_TAPS

typedef struct {
    vec pred[2], slope[2];              /* P[n], P[n] - P[n-1] */
    vec tap0[2], tap1[2];               /* 2 d[0], 2 d[1] */
    vec unbias[2];                      /* UNBIAS() of the byte taps */
    vec half_length[2];                 /* samples decoded at probability 1/2 */
    vec extra_tap[EXTRA_TAPS][2];
    vec diff8[PART];                    /* byte taps */
    vec bit16[2][HISTORY + PART];       /* decoded bits as 16-bit masks */
    vec bit8[PART];                     /* decoded bits as byte masks */
    vec fir[PART];                      /* biased byte sums */
    vec out[BLOCK / 8];                 /* packed output of this block */
    vec prob[DST_MAX_PROB_LENGTH];
} channel_t;

struct dst_lanes_s {
    vec range[2], code[2], win1[2], win0[2];
    constants_t constants;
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
    ALIGNED(16) uint64_t w[HALF_LANES / 2];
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
    split_words(w, win1, win0);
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

/** Pointers to a channel, displaced so that a constant index reaches the
 *  samples of the current kernel call. */
typedef struct {
    channel_t *base;
    channel_t *now;     /* arrays with an element per sample */
    channel_t *out;     /* arrays with an element per 8 samples */
} cursor_t;

static sa_always_inline cursor_t next_channel(cursor_t c)
{
    c.base++;
    c.now++;
    c.out++;
    return c;
}

#define BIT16(c, half, i) ((c).now->bit16[half][HISTORY + (i)])

/**
 * Decode one sample of channel `ac` with the prediction in `in` (if decode),
 * and predict sample `pr_i` of channel `pr` into `next` (if predict).
 */
static sa_always_inline void phase(dst_lanes_t *s, coder_t *c, const shape_t shape,
                                   int time, int window,
                                   int decode, cursor_t ac, int ac_i, const prediction_t *in,
                                   int predict, cursor_t pr, int pr_i, prediction_t *next,
                                   vec carry[2], vec bits[2], int bits_valid)
{
    const constants_t *k = &s->constants;
    const int length = shape.prob_length;
    const int scaled = SCALED(length);
    vec q0, q1, rest0, rest1, hit0, hit1, r0, r1, c0, c1, v0, v1, up[2], in_count[2];
    vec sum, d0, d1, p0, p1, index, t[DST_MAX_PROB_LENGTH / 2];
    channel_t *const ch = pr.base;
    int n = length, i, level;

    /* Constants loaded anew in each phase need no register, nor stack, between */
    PIN_POINTER(k);
    if (decode) {
        q0 = interval(k, c->range[0], in->prob[0]);
        q1 = interval(k, c->range[1], in->prob[1]);
        PIN(q0);
        PIN(q1);
    }
    if (predict) {
        sum = pr.now->fir[pr_i];
        if (pr_i == 3)
            sum = ADD8(sum, AND(ch->diff8[2], pr.now->bit8[0]));
        d0 = DOUBLE_LO(k, sum, ch->unbias[0]);
        d1 = DOUBLE_HI(k, sum, ch->unbias[1]);
        d0 = ADD16(d0, ch->slope[0]);
        d1 = ADD16(d1, ch->slope[1]);
        if (shape.wide) {
            UNROLL(4)
            for (i = 0; i < EXTRA_TAPS; i++) {
                d0 = ADD16(d0, AND(ch->extra_tap[i][0], BIT16(pr, 0, pr_i - 3 - i)));
                d1 = ADD16(d1, AND(ch->extra_tap[i][1], BIT16(pr, 1, pr_i - 3 - i)));
            }
        }
        d0 = ADD16(d0, AND(ch->tap1[0], BIT16(pr, 0, pr_i - 2)));
        d1 = ADD16(d1, AND(ch->tap1[1], BIT16(pr, 1, pr_i - 2)));
        d0 = ADD16(d0, AND(ch->tap0[0], bits_valid ? bits[0] : BIT16(pr, 0, pr_i - 1)));
        d1 = ADD16(d1, AND(ch->tap0[1], bits_valid ? bits[1] : BIT16(pr, 1, pr_i - 1)));
        ch->slope[0] = d0;
        ch->slope[1] = d1;
        PIN(d0);
        PIN(d1);
    }
    if (decode) {
        rest0 = SUB16(c->range[0], q0);
        rest1 = SUB16(c->range[1], q1);
        hit0 = GT16(rest0, c->code[0]);
        hit1 = GT16(rest1, c->code[1]);
        PIN(hit0);
        PIN(hit1);
    }
    if (predict) {
        p0 = ADD16(ch->pred[0], d0);
        p1 = ADD16(ch->pred[1], d1);
        ch->pred[0] = p0;
        ch->pred[1] = p1;
        PIN(p0);
        PIN(p1);
    }
    if (decode) {
        r0 = BLEND8(q0, rest0, hit0);
        r1 = BLEND8(q1, rest1, hit1);
        c0 = SUB16(c->code[0], ANDNOT(hit0, rest0));
        c1 = SUB16(c->code[1], ANDNOT(hit1, rest1));
        v0 = XOR(in->sign[0], hit0);
        v1 = XOR(in->sign[1], hit1);
        BIT16(ac, 0, ac_i) = v0;
        BIT16(ac, 1, ac_i) = v1;
        bits[0] = v0;
        bits[1] = v1;
        PIN(r0);
        PIN(r1);
    }
    if (predict) {
        next->sign[0] = SIGN16(p0);
        next->sign[1] = SIGN16(p1);
        index = table_index(k, p0, p1, scaled);
        PIN(index);
    }
    if (decode) {
        vec packed;

        shift_counts(k, r0, r1, up, in_count);

        packed = PACK_MASKS(v0, v1);
        ac.now->bit8[ac_i] = packed;
        ac.out->out[0] = SUB8(ADD8(ac.out->out[0], ac.out->out[0]), packed);
    }
    if (predict) {
        vec bit = index_bit(k, index, 0, length, scaled);

        UNROLL(32)
        for (i = 0; i < n / 2; i++)
            t[i] = LOOKUP8(ch->prob[2 * i], ch->prob[2 * i + 1], bit);
        if (n & 1)
            t[n / 2] = ch->prob[n - 1];
        n = (n + 1) / 2;
        PIN(t[0]);
    }
    if (decode) {
        c->range[0] = SHIFT_UP(r0, up[0]);
        c->range[1] = SHIFT_UP(r1, up[1]);
        c->code[0] = OR(SHIFT_UP(c0, up[0]), SHIFT_IN(c->win1[0], in_count[0]));
        c->code[1] = OR(SHIFT_UP(c1, up[1]), SHIFT_IN(c->win1[1], in_count[1]));
        PIN(c->range[0]);
        PIN(c->range[1]);
    }
    if (predict) {
        UNROLL(6)
        for (level = 1; level < 6; level++) {
            vec bit;

            if (n == 1)
                break;
            bit = index_bit(k, index, level, length, scaled);
            UNROLL(32)
            for (i = 0; i < n / 2; i++)
                t[i] = LOOKUP8(t[2 * i], t[2 * i + 1], bit);
            if (n & 1)
                t[n / 2] = t[n - 1];
            n = (n + 1) / 2;
        }
        next->prob[0] = WIDEN_LO(t[0]);
        next->prob[1] = WIDEN_HI(t[0]);
        if (shape.start) {
            const vec now = SPLAT16(time + pr_i);
            const vec even = SPLAT16(128);

            next->prob[0] = BLEND8(next->prob[0], even, GT16(ch->half_length[0], now));
            next->prob[1] = BLEND8(next->prob[1], even, GT16(ch->half_length[1], now));
        }
    }
    if (decode) {
        c->win1[0] = SHIFT_UP(c->win1[0], up[0]);
        c->win1[1] = SHIFT_UP(c->win1[1], up[1]);
        if (window == WINDOW_FIRST) {
            carry[0] = up[0];
            carry[1] = up[1];
        } else {
            vec w0 = c->win0[0], w1 = c->win0[1];

            if (window == WINDOW_SECOND)
                join_shifts(up, in_count, carry);
            c->win1[0] = OR(c->win1[0], SHIFT_IN(w0, in_count[0]));
            c->win1[1] = OR(c->win1[1], SHIFT_IN(w1, in_count[1]));
            c->win0[0] = SHIFT_UP(w0, up[0]);
            c->win0[1] = SHIFT_UP(w1, up[1]);
            /* win0 holds the marker while at least 16 bits remain; a phase
             * consumes at most 8 */
            UNROLL(2)
            for (i = 0; i < 2; i++) {
                if (unlikely(ANY_ZERO16(c->win0[i]))) {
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
    const intptr_t out_offset = (time % BLOCK / 8) * (intptr_t)sizeof(vec);
    cursor_t first = {
        s->channel,
        (channel_t *)((char *)s->channel + offset),
        (channel_t *)((char *)s->channel + out_offset)
    };
    cursor_t ch;
    prediction_t a, b;
    vec carry[2], bits[2];
    coder_t c;
    int i;

    PIN_POINTER(first.now);
    PIN_POINTER(first.out);
    UNROLL(2)
    for (i = 0; i < 2; i++) {
        c.range[i] = s->range[i];
        c.code[i] = s->code[i];
        c.win1[i] = s->win1[i];
        c.win0[i] = s->win0[i];
    }

    phase(s, &c, shape, time, 0, 0, first, 0, NULL, 1, first, 0, &a, carry, bits, 0);
    UNROLL(4)
    for (i = 0; i < STEP; i++) {
        const int more = i + 1 < STEP;

        if (shape.stereo) {
            const cursor_t second = next_channel(first);

            phase(s, &c, shape, time, WINDOW_FIRST, 1, first, i, &a,
                  1, second, i, &b, carry, bits, i > 0);
            phase(s, &c, shape, time, WINDOW_SECOND, 1, second, i, &b,
                  more, first, i + 1, &a, carry, bits, 1);
        } else {
            ch = first;
            do {
                const cursor_t next = next_channel(ch);

                phase(s, &c, shape, time, WINDOW_EACH, 1, ch, i, &a,
                      1, next, i, &b, carry, bits, 0);
                a = b;
                ch = next;
            } while (ch.base != end - 1);
            phase(s, &c, shape, time, WINDOW_EACH, 1, ch, i, &a,
                  more, first, i + 1, &b, carry, bits, 0);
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
KERNELS(12) KERNELS(16) KERNELS(24) KERNELS(32) KERNELS(48) KERNELS(64)
KERNEL(kernel_start, DST_MAX_PROB_LENGTH, 1, 1, 0)

#define KERNEL_ENTRY(n) { n, kernel_stereo_##n, kernel_multi_##n, kernel_wide_##n }

static const struct {
    int prob_length;
    kernel_fn stereo, multi, wide;
} kernels[] = {
    KERNEL_ENTRY(2), KERNEL_ENTRY(3), KERNEL_ENTRY(4), KERNEL_ENTRY(5),
    KERNEL_ENTRY(6), KERNEL_ENTRY(7), KERNEL_ENTRY(8), KERNEL_ENTRY(12),
    KERNEL_ENTRY(16), KERNEL_ENTRY(24), KERNEL_ENTRY(32), KERNEL_ENTRY(48),
    KERNEL_ENTRY(64),
};

/*============================================================================
 * Byte FIR, inside a block
 *============================================================================*/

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

/** Bits [0, 8) onto samples [8, 16). */
static sa_noinline void push_8(channel_t *ch, channel_t *end)
{
    int i;

    do {
        const vec b0 = ch->bit8[0], b1 = ch->bit8[1], b2 = ch->bit8[2], b3 = ch->bit8[3];
        const vec b4 = ch->bit8[4], b5 = ch->bit8[5], b6 = ch->bit8[6], b7 = ch->bit8[7];

        for (i = 0; i < 8; i++) {
            const vec *d = ch->diff8 + i;
            vec f = ch->fir[8 + i];

            f = ADD8(f, AND(b7, d[0]));
            f = ADD8(f, AND(b6, d[1]));
            f = ADD8(f, AND(b5, d[2]));
            f = ADD8(f, AND(b4, d[3]));
            f = ADD8(f, AND(b3, d[4]));
            f = ADD8(f, AND(b2, d[5]));
            f = ADD8(f, AND(b1, d[6]));
            f = ADD8(f, AND(b0, d[7]));
            ch->fir[8 + i] = f;
        }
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
            t[2 * i] = LO8(r[i], r[i + 8]);
            t[2 * i + 1] = HI8(r[i], r[i + 8]);
        }
        UNROLL(8)
        for (i = 0; i < 8; i++) {
            r[2 * i] = LO8(t[i], t[i + 8]);
            r[2 * i + 1] = HI8(t[i], t[i + 8]);
        }
    }
}

/** Spread the sums of the coming part from per-lane to per-sample order. */
static sa_noinline void load_sums(dst_lanes_t *s, int channels, int first)
{
    int c, i;

    for (c = 0; c < channels; c++) {
        vec r[PART];

        UNROLL(16)
        for (i = 0; i < PART; i++)
            r[i] = LOAD_PARTS(s->future[i][c] + first, sizeof(s->future[0]));
        transpose16(r);
        UNROLL(16)
        for (i = 0; i < PART; i++)
            s->channel[c].fir[i] = r[i];
    }
}

static sa_always_inline void store_row_offsets(uint16_t *dst, vec nibbles)
{
    const vec row = SPLAT16(ROW);

    ((vec *)dst)[0] = MUL16(WIDEN_FIRST(nibbles), row);
    ((vec *)dst)[1] = MUL16(WIDEN_LAST(nibbles), row);
}

/** Look up the table rows that the 16 samples from `first` select. */
static sa_always_inline void find_rows(dst_lanes_t *s, int channels, int first)
{
    const vec low = SPLAT8(15);
    int c, i;

    for (c = 0; c < channels; c++) {
        for (i = first / 8; i < (first + PART) / 8; i++) {
            const vec x = s->channel[c].out[i];

            store_row_offsets(s->row_offset[c][i][0], AND(x, low));
            store_row_offsets(s->row_offset[c][i][1], AND(SHR16(x, 4), low));
        }
    }
}

/** Table row for nibble `n` of the block, counted from the newest. */
static sa_always_inline const uint8_t *row_of(const dst_lanes_t *s, int c, int lane, int n)
{
    return s->rows[lane][c] + s->row_offset[c][BLOCK / 8 - 1 - n / 2][n & 1][lane];
}

/* The tables of all lanes exceed the L1 cache. Channels usually share a filter,
 * so the passes below visit them lane by lane, and alternate their direction:
 * each starts with the tables that the previous one used last. */

/** Add the `count` samples before sample `to` to the next `count` sums. */
static sa_always_inline void fir_near(dst_lanes_t *s, int channels, int to, int count, int backward)
{
    const int newest = (BLOCK - to) / 4;
    int i, c, n;

    find_rows(s, channels, to - PART);
    for (i = 0; i < LANES; i++) {
        const int lane = backward ? LANES - 1 - i : i;

        for (c = 0; c < channels; c++) {
            part_t *sums = (part_t *)(s->future[lane][c] + to), x = sums[0], y = sums[count / PART - 1];

            UNROLL(8)
            for (n = newest; n < newest + count / 4; n++) {
                const uint8_t *row = row_of(s, c, lane, n) + n * 4 - (BLOCK - to);

                x = PART_ADD8(x, PART_LOADU(row));
                if (count > PART)
                    y = PART_ADD8(y, PART_LOADU(row + PART));
            }
            sums[0] = x;
            if (count > PART)
                sums[1] = y;
        }
    }
}

static sa_noinline void fir_near_16(dst_lanes_t *s, int channels, int to)
{
    if (to == PART)
        fir_near(s, channels, PART, PART, 0);
    else
        fir_near(s, channels, 3 * PART, PART, 0);
}

static sa_noinline void fir_near_32(dst_lanes_t *s, int channels)
{
    fir_near(s, channels, 2 * PART, 2 * PART, 1);
}

/**
 * Add the finished block to every sample it reaches in later blocks.
 *
 * Nibble n first reaches past the block with tap 4 n. Loads from there would
 * often straddle cache lines, so all rows are read from multiples of 16: those
 * with the same n % 4 are added up, and the sums are moved by 4 bytes in between.
 */
static sa_noinline void fir_far(dst_lanes_t *s, int channels)
{
    enum { COLUMNS = LAST_TAP / sizeof(vec) + 1, CARRIED = COLUMNS - BLOCK / sizeof(vec) };
    int lane, c, class, m, i;

    find_rows(s, channels, BLOCK - PART);
    for (lane = LANES - 1; lane >= 0; lane--) {
        for (c = 0; c < channels; c++) {
            uint8_t *sums = s->future[lane][c];
            const vec bias = SPLAT8(s->bias[lane][c]);
            const uint8_t *row[4];
            vec x[COLUMNS];

            UNROLL(4)
            for (class = 3; class >= 0; class--) {
                UNROLL(4)
                for (m = 0; m < 4; m++) {
                    row[m] = row_of(s, c, lane, class + 4 * m);
                    PIN_POINTER(row[m]);
                }
                UNROLL(4)
                for (m = 0; m < 4; m++) {
                    UNROLL(10)
                    for (i = 0; i < COLUMNS; i++) {
                        const int tap = i * (int)sizeof(vec) + 16 * m;

                        if (tap > LAST_TAP)
                            continue;
                        if (m == 0 && class == 3)
                            x[i] = LOAD_ROW(row[m] + tap);
                        else
                            x[i] = ADD8(x[i], LOAD_ROW(row[m] + tap));
                        PIN(x[i]);
                    }
                }
                if (class > 0) {
                    UNROLL(10)
                    for (i = 0; i < COLUMNS; i++)
                        x[i] = SKIP4(x[i], i + 1 < COLUMNS ? x[i + 1] : ZERO);
                }
            }
            UNROLL(10)
            for (i = 0; i < COLUMNS; i++)
                *(vec *)(sums + i * sizeof(vec)) =
                    ADD8(x[i], i < CARRIED ? *(const vec *)(sums + BLOCK + i * sizeof(vec)) : bias);
        }
    }
}

/*============================================================================
 * Output
 *============================================================================*/

/** Write the samples of a block to the interleaved frame buffers. */
static sa_noinline void store_output(const dst_lanes_t *s, int channels,
                                     uint8_t *const outputs[LANES], int byte)
{
    ALIGNED(32) uint8_t bytes[DST_MAX_CHANNELS][LANES][8];
    int c, i, part, lane;

    for (c = 0; c < channels; c++) {
        const vec *x = s->channel[c].out;
        vec a[8], b[8], r[8];

        for (i = 0; i < 4; i++) {
            a[2 * i] = LO8(x[i], x[i + 4]);
            a[2 * i + 1] = HI8(x[i], x[i + 4]);
        }
        for (i = 0; i < 4; i++) {
            b[2 * i] = LO8(a[i], a[i + 4]);
            b[2 * i + 1] = HI8(a[i], a[i + 4]);
        }
        for (i = 0; i < 4; i++) {
            r[2 * i] = LO8(b[i], b[i + 4]);
            r[2 * i + 1] = HI8(b[i], b[i + 4]);
        }
        for (i = 0; i < 8; i++)
            for (part = 0; part < LANES / 16; part++)
                memcpy(bytes[c][16 * part + 2 * i], (const uint8_t *)&r[i] + 16 * part, 16);
    }

    for (lane = 0; lane < LANES; lane++) {
        uint8_t *out = outputs[lane] + byte * channels;

        if (channels == 2) {
            store_interleaved(out, bytes[0][lane], bytes[1][lane]);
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
    uint8_t probs[DST_MAX_PROB_LENGTH];
    int bias = 0, pred = 0, owner, i, bit;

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
    for (i = 0; i < PART; i++)
        SET8(ch->diff8[i], lane, taps[i]);
    SET16(ch->unbias[half], element, UNBIAS(bias));
    s->bias[lane][c] = (uint8_t)bias;

    SET16(ch->half_length[half], element,
          frame->header.half_prob[c] ? (int)frame->header.filters.length[filter] : 0);
    for (i = 0; i < DST_MAX_PROB_LENGTH; i++) {
        int last = (int)frame->header.probs.length[table] - 1;

        probs[i] = (uint8_t)frame->header.probs.coeff[table][i < last ? i : last];
    }
    if (LOOKUP_XOR_FORM) {
        for (bit = 1; bit < DST_MAX_PROB_LENGTH; bit *= 2)
            for (i = 0; i < DST_MAX_PROB_LENGTH; i++)
                if (i & bit)
                    probs[i] ^= probs[i - bit];
    }
    for (i = 0; i < DST_MAX_PROB_LENGTH; i++)
        SET8(ch->prob[i], lane, probs[i]);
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
    int longest = 1, i_run, lane, i, t;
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
    i_run = i;
    run = s->wide ? kernels[i].wide : channels == 2 ? kernels[i].stereo : kernels[i].multi;

    for (t = 0; t < samples; t += BLOCK) {
        const int start = t < DST_MAX_FILTER_LENGTH;
        kernel_fn f = start ? kernel_start : run;
        int at;

        if (t == 0 || t == DST_MAX_FILTER_LENGTH)
            set_constants(&s->constants, start ? DST_MAX_PROB_LENGTH : kernels[i_run].prob_length);

        for (at = 0; at < BLOCK; at += PART) {
            load_sums(s, channels, at);
            f(s, end, 0, t + at);
            push_4(s->channel, end, 0);
            f(s, end, step, t + at + STEP);
            push_8(s->channel, end);
            f(s, end, 2 * step, t + at + 2 * STEP);
            push_4(s->channel, end, 8);
            f(s, end, 3 * step, t + at + 3 * STEP);

            for (ch = s->channel; ch != end; ch++) {
                for (i = 0; i < HISTORY; i++) {
                    ch->bit16[0][i] = ch->bit16[0][i + PART];
                    ch->bit16[1][i] = ch->bit16[1][i + PART];
                }
            }
            if (at == BLOCK / 2 - PART)
                fir_near_32(s, channels);
            else if (at < BLOCK - PART)
                fir_near_16(s, channels, at + PART);
        }
        store_output(s, channels, outputs, t / 8);
        fir_far(s, channels);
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
