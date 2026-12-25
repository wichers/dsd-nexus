/*
 * Direct Stream Transfer (DST) decoder
 * Copyright (c) 2014 Peter Ross <pross@xvid.org>
 *
 * This file is part of FFmpeg.
 *
 * FFmpeg is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * FFmpeg is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with FFmpeg; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA
 */

/**
 * @file decoder.c
 * @brief DST decoder - single-frame public API and core decoding algorithm
 *
 * ISO/IEC 14496-3 Part 3 Subpart 10: Technical description of lossless
 * coding of oversampled audio
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#include <libdst/decoder.h>

#include <libsautil/attributes.h>
#include <libsautil/get_bits.h>
#include <libsautil/mem_internal.h>
#include <libsautil/mem.h>
#include <libsautil/reverse.h>
#include <libsautil/intreadwrite.h>
#include <libsautil/mathops.h>
#include <libsautil/intmath.h>
#include <libsautil/macros.h>
#include <libsautil/error.h>
#include <libsautil/log.h>

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/*============================================================================
 * Constants
 *============================================================================*/

#define DST_MAX_CHANNELS 6
#define DST_MAX_ELEMENTS (2 * DST_MAX_CHANNELS)

#define DSD_FS44(sample_rate) (sample_rate / 44100)
#define DST_SAMPLES_PER_FRAME(sample_rate) (588 * DSD_FS44(sample_rate))

/* Extra bytes the bit reader may load beyond the end of a frame */
#define DST_INPUT_PADDING 8

/*============================================================================
 * Internal types
 *============================================================================*/

typedef struct dst_arith_coder_s {
    unsigned int a;
    unsigned int c;
} dst_arith_coder_t;

typedef struct dst_table_s {
    unsigned int elements;
    unsigned int length[DST_MAX_ELEMENTS];
    int coeff[DST_MAX_ELEMENTS][128];
} dst_table_t;

/** Everything a frame states ahead of its arithmetic coded data */
typedef struct dst_frame_header_s {
    unsigned int filter_map[DST_MAX_CHANNELS];  /* Channel to element of filters */
    unsigned int prob_map[DST_MAX_CHANNELS];    /* Channel to element of probs */
    unsigned int half_prob[DST_MAX_CHANNELS];
    dst_table_t filters;
    dst_table_t probs;
    int code_position;                          /* First bit of the coded data */
} dst_frame_header_t;

#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 4324) /* structure was padded due to alignment specifier */
#endif

struct dst_decoder_s {
    DECLARE_ALIGNED(64, uint8_t, status)[DST_MAX_CHANNELS][16];
    DECLARE_ALIGNED(16, int16_t, filter)[DST_MAX_ELEMENTS][16][256];
    int channels;
    int sample_rate;
    GetBitContext gb;
    dst_arith_coder_t ac;
    dst_frame_header_t header;
    int input_capacity;
    uint8_t *input;             /* Padded copy of the frame being decoded */
};

#ifdef _MSC_VER
#pragma warning(pop)
#endif

/*============================================================================
 * Prediction coefficient tables
 *============================================================================*/

static const int8_t fsets_code_pred_coeff[3][3] = {
    {  -8 },
    { -16,  8 },
    {  -9, -5, 6 },
};

static const int8_t probs_code_pred_coeff[3][3] = {
    {  -8 },
    { -16,  8 },
    { -24, 24, -8 },
};

/*============================================================================
 * Internal decoding functions
 *============================================================================*/

static int read_map(GetBitContext *gb, dst_table_t *t, unsigned int map[DST_MAX_CHANNELS], int channels)
{
    int ch;
    t->elements = 1;
    map[0] = 0;
    if (!get_bits1(gb)) {
        for (ch = 1; ch < channels; ch++) {
            int bits = sa_log2(t->elements) + 1;
            map[ch] = get_bits(gb, bits);
            if (map[ch] == t->elements) {
                t->elements++;
                if (t->elements >= DST_MAX_ELEMENTS)
                    return AVERROR_INVALIDDATA;
            } else if (map[ch] > t->elements) {
                return AVERROR_INVALIDDATA;
            }
        }
    } else {
        memset(map, 0, sizeof(*map) * DST_MAX_CHANNELS);
    }
    return 0;
}

/**
 * Read a signed Rice code: a run of zeros ended by a one, `lsb_size` low
 * bits and, unless the value is zero, a sign bit.
 *
 * The run may be longer than the bit cache. Runs whose value cannot be a
 * coefficient difference are rejected.
 */
static int read_rice(GetBitContext *gb, int lsb_size, int *value)
{
    const int max_run = 1024 >> lsb_size;
    int run = 0;
    int v, zeros;
    unsigned int window;

    while (!(window = show_bits(gb, MIN_CACHE_BITS))) {
        skip_bits(gb, MIN_CACHE_BITS);
        run += MIN_CACHE_BITS;
        if (run > max_run)
            return AVERROR_INVALIDDATA;
    }
    zeros = MIN_CACHE_BITS - 1 - sa_log2(window);
    skip_bits(gb, zeros + 1);
    run += zeros;
    if (run > max_run)
        return AVERROR_INVALIDDATA;

    v = run << lsb_size;
    if (lsb_size)
        v |= get_bits(gb, lsb_size);
    if (v && get_bits1(gb))
        v = -v;
    *value = v;
    return 0;
}

static void read_uncoded_coeff(GetBitContext *gb, int *dst, unsigned int elements,
                               int coeff_bits, int is_signed, int offset)
{
    unsigned int i;

    for (i = 0; i < elements; i++) {
        dst[i] = (is_signed ? get_sbits(gb, coeff_bits) : (int)get_bits(gb, coeff_bits)) + offset;
    }
}

static int read_table(GetBitContext *gb, dst_table_t *t, const int8_t code_pred_coeff[3][3],
                      int length_bits, int coeff_bits, int is_signed, int offset)
{
    const int min_coeff = is_signed ? -(1 << (coeff_bits - 1)) : offset;
    const int max_coeff = min_coeff + (1 << coeff_bits) - 1;
    unsigned int i, j, k;

    for (i = 0; i < t->elements; i++) {
        t->length[i] = get_bits(gb, length_bits) + 1;
        if (!get_bits1(gb)) {
            read_uncoded_coeff(gb, t->coeff[i], t->length[i], coeff_bits, is_signed, offset);
        } else {
            unsigned int method = get_bits(gb, 2);
            int lsb_size;

            if (method == 3 || method + 1 > t->length[i])
                return AVERROR_INVALIDDATA;

            read_uncoded_coeff(gb, t->coeff[i], method + 1, coeff_bits, is_signed, offset);

            lsb_size = get_bits(gb, 3);
            for (j = method + 1; j < t->length[i]; j++) {
                int c, x = 0;
                for (k = 0; k < method + 1; k++)
                    x += code_pred_coeff[method][k] * t->coeff[i][j - k - 1];
                if (read_rice(gb, lsb_size, &c) < 0)
                    return AVERROR_INVALIDDATA;
                if (x >= 0)
                    c -= (x + 4) / 8;
                else
                    c += (-x + 3) / 8;
                if (c < min_coeff || c > max_coeff)
                    return AVERROR_INVALIDDATA;
                t->coeff[i][j] = c;
            }
        }
    }
    return 0;
}

/**
 * Parse the header of a compressed frame.
 *
 * @param frame  Frame data, readable for DST_INPUT_PADDING bytes past size
 */
static int read_frame_header(dst_frame_header_t *header, const uint8_t *frame, int size,
                             int channels)
{
    GetBitContext gb;
    int ch, ret, same_map;

    if ((ret = init_get_bits8(&gb, frame, size)) < 0)
        return ret;
    skip_bits1(&gb);

    /* Segmentation (10.4, 10.5, 10.6): one segment shared by all channels */

    if (get_bits(&gb, 3) != 7) {
        sa_log(NULL, SA_LOG_WARNING, "dst: frames with several segments are not supported\n");
        return AVERROR_PATCHWELCOME;
    }

    /* Mapping (10.7, 10.8, 10.9) */

    same_map = get_bits1(&gb);

    if ((ret = read_map(&gb, &header->filters, header->filter_map, channels)) < 0)
        return ret;

    if (same_map) {
        header->probs.elements = header->filters.elements;
        memcpy(header->prob_map, header->filter_map, sizeof(header->prob_map));
    } else if ((ret = read_map(&gb, &header->probs, header->prob_map, channels)) < 0) {
        return ret;
    }

    /* Half Probability (10.10) */

    for (ch = 0; ch < channels; ch++)
        header->half_prob[ch] = get_bits1(&gb);

    /* Filter Coef Sets (10.12) */

    if ((ret = read_table(&gb, &header->filters, fsets_code_pred_coeff, 7, 9, 1, 0)) < 0)
        return ret;

    /* Probability Tables (10.13) */

    if ((ret = read_table(&gb, &header->probs, probs_code_pred_coeff, 6, 7, 0, 1)) < 0)
        return ret;

    /* Encoders drop trailing zeros, so the coded data may be shorter than its register */
    if (get_bits_left(&gb) < 1 || get_bits1(&gb))
        return AVERROR_INVALIDDATA;

    header->code_position = get_bits_count(&gb);
    return 0;
}

static void ac_init(dst_arith_coder_t *ac, GetBitContext *gb)
{
    ac->a = 4095;
    ac->c = get_bits(gb, 12);
}

static sa_always_inline void ac_get(dst_arith_coder_t *ac, GetBitContext *gb, int p, int *e)
{
    unsigned int k = (ac->a >> 8) | ((ac->a >> 7) & 1);
    unsigned int q = k * p;
    unsigned int a_q = ac->a - q;

    *e = ac->c < a_q;
    if (*e) {
        ac->a  = a_q;
    } else {
        ac->a  = q;
        ac->c -= a_q;
    }

    if (ac->a < 2048) {
        int n = 11 - sa_log2(ac->a);
        int left = get_bits_left(gb);
        ac->a <<= n;
        if (left >= n) {
            ac->c = (ac->c << n) | get_bits(gb, n);
        } else {
            ac->c <<= n;
            if (left > 0)
                ac->c |= get_bits(gb, left) << (n - left);
        }
    }
}

static uint8_t prob_dst_x_bit(int c)
{
    return (ff_reverse[c & 127] >> 1) + 1;
}

static int build_filter(int16_t table[DST_MAX_ELEMENTS][16][256], const dst_table_t *fsets)
{
    int i, j, k, l;

    for (i = 0; i < (int)fsets->elements; i++) {
        int length = fsets->length[i];

        for (j = 0; j < 16; j++) {
            int total = sa_clip(length - j * 8, 0, 8);

            for (k = 0; k < 256; k++) {
                int64_t v = 0;

                for (l = 0; l < total; l++)
                    v += (((k >> l) & 1) * 2 - 1) * fsets->coeff[i][j * 8 + l];
                if ((int16_t)v != v)
                    return AVERROR_INVALIDDATA;

                table[i][j][k] = (int16_t) v;
            }
        }
    }
    return 0;
}

/*============================================================================
 * Public API
 *============================================================================*/

int dst_decoder_init(dst_decoder_t **decoder, int channel_count, int sample_rate)
{
    dst_decoder_t *dec;

    if (!decoder) {
        return AVERROR(EINVAL);
    }

    *decoder = NULL;

    if (channel_count < 1 || channel_count > DST_MAX_CHANNELS) {
        sa_log(NULL, SA_LOG_ERROR, "dst: unsupported channel count %d\n", channel_count);
        return AVERROR(EINVAL);
    }
    if (sample_rate != 64 * 44100 && sample_rate != 128 * 44100 && sample_rate != 256 * 44100) {
        sa_log(NULL, SA_LOG_ERROR, "dst: unsupported sample rate %d\n", sample_rate);
        return AVERROR(EINVAL);
    }

    dec = (dst_decoder_t *)sa_calloc(1, sizeof(dst_decoder_t));
    if (!dec) {
        return AVERROR(ENOMEM);
    }

    dec->channels = channel_count;
    dec->sample_rate = sample_rate;
    /* An uncompressed frame is the audio plus one header byte; encoders never exceed it */
    dec->input_capacity = DST_SAMPLES_PER_FRAME(sample_rate) / 8 * channel_count + 1;
    dec->input = (uint8_t *)sa_calloc(1, dec->input_capacity + DST_INPUT_PADDING);
    if (!dec->input) {
        sa_free(dec);
        return AVERROR(ENOMEM);
    }

    *decoder = dec;
    return 0;
}

int dst_decoder_close(dst_decoder_t *decoder)
{
    if (decoder) {
        sa_free(decoder->input);
        sa_free(decoder);
    }
    return 0;
}

int dst_decoder_decode(dst_decoder_t *decoder,
                       const uint8_t *dst_data, int frame_size,
                       uint8_t *dsd_output, int *dsd_output_len)
{
    const dst_frame_header_t *header;
    unsigned i, ch, channels, samples_per_frame;
    int dst_x_bit, ret, dsd_size;
    GetBitContext *gb;
    dst_arith_coder_t *ac;

    if (!decoder || !dst_data || !dsd_output || !dsd_output_len) {
        return AVERROR(EINVAL);
    }

    *dsd_output_len = 0;
    header = &decoder->header;
    samples_per_frame = DST_SAMPLES_PER_FRAME(decoder->sample_rate);
    channels = decoder->channels;
    dsd_size = decoder->input_capacity - 1;
    gb = &decoder->gb;
    ac = &decoder->ac;

    if (frame_size <= 1 || frame_size > decoder->input_capacity)
        return AVERROR_INVALIDDATA;

    if (!(dst_data[0] & 0x80)) {
        if ((dst_data[0] & 0x3F) || frame_size != decoder->input_capacity)
            return AVERROR_INVALIDDATA;
        memcpy(dsd_output, dst_data + 1, dsd_size);
        *dsd_output_len = dsd_size;
        return 0;
    }

    memcpy(decoder->input, dst_data, frame_size);
    memset(decoder->input + frame_size, 0, DST_INPUT_PADDING);

    if ((ret = read_frame_header(&decoder->header, decoder->input, frame_size, channels)) < 0)
        return ret;
    if ((ret = build_filter(decoder->filter, &header->filters)) < 0)
        return ret;

    /* Arithmetic Coded Data (10.11) */

    if ((ret = init_get_bits8(gb, decoder->input, frame_size)) < 0)
        return ret;
    skip_bits_long(gb, header->code_position);
    ac_init(ac, gb);

    memset(decoder->status, 0xAA, sizeof(decoder->status));
    memset(dsd_output, 0, dsd_size);

    ac_get(ac, gb, prob_dst_x_bit(header->filters.coeff[0][0]), &dst_x_bit);

    for (i = 0; i < samples_per_frame; i++) {
        for (ch = 0; ch < channels; ch++) {
            const unsigned felem = header->filter_map[ch];
            int16_t (*filter)[256] = decoder->filter[felem];
            uint8_t *status = decoder->status[ch];
            int prob, residual, v;

#define F(x) filter[(x)][status[(x)]]
            const int16_t predict = F( 0) + F( 1) + F( 2) + F( 3) +
                                    F( 4) + F( 5) + F( 6) + F( 7) +
                                    F( 8) + F( 9) + F(10) + F(11) +
                                    F(12) + F(13) + F(14) + F(15);
#undef F

            if (!header->half_prob[ch] || i >= header->filters.length[felem]) {
                unsigned pelem = header->prob_map[ch];
                unsigned index = FFABS(predict) >> 3;
                prob = header->probs.coeff[pelem][SAMIN(index, header->probs.length[pelem] - 1)];
            } else {
                prob = 128;
            }

            ac_get(ac, gb, prob, &residual);
            v = ((predict >> 15) ^ residual) & 1;
            dsd_output[(i >> 3) * channels + ch] |= v << (7 - (i & 0x7 ));

            SA_WL64A(status + 8, (SA_RL64A(status + 8) << 1) | ((SA_RL64A(status) >> 63) & 1));
            SA_WL64A(status, (SA_RL64A(status) << 1) | v);
        }
    }

    *dsd_output_len = dsd_size;
    return 0;
}
