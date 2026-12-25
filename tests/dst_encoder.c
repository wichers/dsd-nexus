/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * DSD-Nexus is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * DSD-Nexus is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with DSD-Nexus; if not, see <https://www.gnu.org/licenses/>.
 */

#include "dst_encoder.h"

#include <stdlib.h>
#include <string.h>

static int s_longest_run;

typedef struct bit_writer_s {
    uint8_t *data;
    size_t capacity;            /* In bits */
    size_t count;
    int overflow;
} bit_writer_t;

static void put_bits(bit_writer_t *w, unsigned int value, int bits)
{
    while (bits-- > 0) {
        if (w->count >= w->capacity) {
            w->overflow = 1;
            return;
        }
        if ((value >> bits) & 1)
            w->data[w->count >> 3] |= (uint8_t)(0x80 >> (w->count & 7));
        w->count++;
    }
}

/* Add 1 to the number whose last bit is just before position `end` */
static void propagate_carry(bit_writer_t *w, size_t end)
{
    while (end-- > 0) {
        w->data[end >> 3] ^= (uint8_t)(0x80 >> (end & 7));
        if (w->data[end >> 3] & (0x80 >> (end & 7)))
            return;
    }
}

static void put_rice(bit_writer_t *w, int value, int lsb_size)
{
    const int magnitude = abs(value);
    const int run = magnitude >> lsb_size;
    int i;

    if (run > s_longest_run)
        s_longest_run = run;
    for (i = 0; i < run; i++)
        put_bits(w, 0, 1);
    put_bits(w, 1, 1);
    put_bits(w, (unsigned int)magnitude & ((1U << lsb_size) - 1), lsb_size);
    if (magnitude)
        put_bits(w, value < 0, 1);
}

static void put_table(bit_writer_t *w, const int *coeff, int length, int length_bits,
                      int coeff_bits, int offset, const int predictor[3][3],
                      int method, int lsb_size)
{
    int i, k;

    put_bits(w, (unsigned int)(length - 1), length_bits);
    if (method < 0 || method >= length) {
        put_bits(w, 0, 1);
        for (i = 0; i < length; i++)
            put_bits(w, (unsigned int)(coeff[i] - offset) & ((1U << coeff_bits) - 1), coeff_bits);
        return;
    }

    put_bits(w, 1, 1);
    put_bits(w, (unsigned int)method, 2);
    for (i = 0; i <= method; i++)
        put_bits(w, (unsigned int)(coeff[i] - offset) & ((1U << coeff_bits) - 1), coeff_bits);
    put_bits(w, (unsigned int)lsb_size, 3);
    for (; i < length; i++) {
        int x = 0;
        for (k = 0; k <= method; k++)
            x += predictor[method][k] * coeff[i - k - 1];
        put_rice(w, coeff[i] + (x >= 0 ? (x + 4) / 8 : -((-x + 3) / 8)), lsb_size);
    }
}

typedef struct range_encoder_s {
    bit_writer_t *w;
    unsigned int range;
    unsigned int low;           /* 12-bit register, plus a carry in bit 12 */
} range_encoder_t;

static void encode_bit(range_encoder_t *e, int bit, int p)
{
    const unsigned int k = (e->range >> 8) | ((e->range >> 7) & 1);
    const unsigned int q = k * (unsigned int)p;
    const unsigned int upper = e->range - q;

    if (bit) {
        e->range = upper;
    } else {
        e->low += upper;
        e->range = q;
    }
    if (e->low & 0x1000) {
        propagate_carry(e->w, e->w->count);
        e->low &= 0xFFF;
    }
    while (e->range < 2048) {
        put_bits(e->w, e->low >> 11, 1);
        e->low = (e->low << 1) & 0xFFF;
        e->range <<= 1;
    }
}

static int reverse7(int c)
{
    int r = 0, i;
    for (i = 0; i < 7; i++)
        r |= ((c >> i) & 1) << (6 - i);
    return r;
}

size_t dst_test_encode(const dst_test_params_t *p, const uint8_t *dsd,
                       uint8_t *out, size_t capacity)
{
    static const int filter_predictor[3][3] = { { -8 }, { -16, 8 }, { -9, -5, 6 } };
    static const int prob_predictor[3][3] = { { -8 }, { -16, 8 }, { -24, 24, -8 } };
    const int elements = p->separate_elements ? p->channels : 1;
    int history[6][256];        /* +1 or -1; the last 128 bits, twice in a row */
    bit_writer_t w = { out, capacity * 8, 0, 0 };
    range_encoder_t e = { &w, 4095, 0 };
    size_t size;
    int ch, i, t;

    memset(out, 0, capacity);
    s_longest_run = 0;

    put_bits(&w, 0xF, 4);       /* Compressed, one segment for all channels */
    put_bits(&w, 1, 1);         /* Same mapping for filters and probabilities */
    put_bits(&w, !p->separate_elements, 1);
    if (p->separate_elements) {
        for (ch = 1; ch < p->channels; ch++) {
            int bits = 1;
            while ((ch >> bits) != 0)
                bits++;
            put_bits(&w, (unsigned int)ch, bits);
        }
    }
    for (ch = 0; ch < p->channels; ch++)
        put_bits(&w, (unsigned int)p->half_prob, 1);
    for (i = 0; i < elements; i++)
        put_table(&w, p->filter, p->filter_length, 7, 9, 0, filter_predictor, p->method, p->lsb_size);
    for (i = 0; i < elements; i++)
        put_table(&w, p->prob, p->prob_length, 6, 7, 1, prob_predictor, p->method, p->lsb_size);
    put_bits(&w, 0, 1);

    for (ch = 0; ch < p->channels; ch++) {
        for (t = 0; t < 256; t++)
            history[ch][t] = (t & 1) ? 1 : -1;
    }

    encode_bit(&e, 0, reverse7(p->filter[0] & 127) + 1);

    for (i = 0; i < DST_TEST_CHANNEL_BYTES * 8; i++) {
        for (ch = 0; ch < p->channels; ch++) {
            const int bit = (dsd[(i >> 3) * p->channels + ch] >> (7 - (i & 7))) & 1;
            const int newest = 127 - (i & 127);
            const int *past = &history[ch][newest + 1];
            int predict = 0;
            int index, prob = 128;

            for (t = 0; t < p->filter_length; t++)
                predict += past[t] * p->filter[t];
            if (!p->half_prob || i >= p->filter_length) {
                index = abs(predict) >> 3;
                prob = p->prob[index < p->prob_length ? index : p->prob_length - 1];
            }
            encode_bit(&e, bit ^ (predict < 0), prob);

            history[ch][newest] = history[ch][newest + 128] = bit ? 1 : -1;
        }
    }
    put_bits(&w, e.low, 12);

    if (w.overflow)
        return 0;
    size = (w.count + 7) / 8;
    while (size > 2 && out[size - 1] == 0)
        size--;
    return size;
}

size_t dst_test_encode_raw(int channels, const uint8_t *dsd, uint8_t *out)
{
    out[0] = 0;
    memcpy(out + 1, dsd, (size_t)channels * DST_TEST_CHANNEL_BYTES);
    return (size_t)channels * DST_TEST_CHANNEL_BYTES + 1;
}

int dst_test_longest_run(void)
{
    return s_longest_run;
}

void dst_test_default_params(dst_test_params_t *params, int channels)
{
    /* The signal nearly repeats every 8 samples: predict from 8 and 16 back */
    static const int filter[16] = { 0, 0, 0, 0, 0, 0, 0, 200, 0, 0, 0, 0, 0, 0, 0, 100 };
    static const int prob[40] = {
        64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 60, 50, 40, 40, 40, 40, 40, 40,
        40, 40, 40, 40, 40, 40, 40, 40, 40, 40, 40, 40, 30, 30, 20, 15, 12, 10, 10, 10
    };

    memset(params, 0, sizeof(*params));
    params->channels = channels;
    params->filter = filter;
    params->filter_length = 16;
    params->prob = prob;
    params->prob_length = 40;
    params->method = -1;
}

void dst_test_signal(uint8_t *dsd, int channels, unsigned int seed)
{
    uint32_t x = seed * 2654435761U + 1;
    int i;

    for (i = 0; i < DST_TEST_CHANNEL_BYTES * channels; i++) {
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        dsd[i] = 0x69;
        if ((x & 7) == 0)
            dsd[i] ^= (uint8_t)(1 << ((x >> 8) & 7));
    }
}
