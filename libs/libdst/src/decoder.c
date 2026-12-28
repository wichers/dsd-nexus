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

#include "frame_header.h"

#include <libsautil/attributes.h>
#include <libsautil/get_bits.h>
#include <libsautil/mem_internal.h>
#include <libsautil/mem.h>
#include <libsautil/reverse.h>
#include <libsautil/intreadwrite.h>
#include <libsautil/mathops.h>
#include <libsautil/intmath.h>
#include <libsautil/macros.h>
#include <libsautil/log.h>

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/*============================================================================
 * Constants
 *============================================================================*/

#define DSD_FS44(sample_rate) (sample_rate / 44100)
#define DST_SAMPLES_PER_FRAME(sample_rate) (588 * DSD_FS44(sample_rate))

/*============================================================================
 * Internal types
 *============================================================================*/

typedef struct dst_arith_coder_s {
    unsigned int a;
    unsigned int c;
} dst_arith_coder_t;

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
 * Internal decoding functions
 *============================================================================*/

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
                    return DST_ERROR_INVALID_DATA;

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
        return DST_ERROR_INVALID_ARG;
    }

    *decoder = NULL;

    if (channel_count < 1 || channel_count > DST_MAX_CHANNELS) {
        sa_log(NULL, SA_LOG_ERROR, "dst: unsupported channel count %d\n", channel_count);
        return DST_ERROR_INVALID_ARG;
    }
    if (sample_rate != 64 * 44100 && sample_rate != 128 * 44100 && sample_rate != 256 * 44100) {
        sa_log(NULL, SA_LOG_ERROR, "dst: unsupported sample rate %d\n", sample_rate);
        return DST_ERROR_INVALID_ARG;
    }

    dec = (dst_decoder_t *)sa_calloc(1, sizeof(dst_decoder_t));
    if (!dec) {
        return DST_ERROR_OUT_OF_MEMORY;
    }

    dec->channels = channel_count;
    dec->sample_rate = sample_rate;
    /* An uncompressed frame is the audio plus one header byte; encoders never exceed it */
    dec->input_capacity = DST_SAMPLES_PER_FRAME(sample_rate) / 8 * channel_count + 1;
    dec->input = (uint8_t *)sa_calloc(1, dec->input_capacity + DST_INPUT_PADDING);
    if (!dec->input) {
        sa_free(dec);
        return DST_ERROR_OUT_OF_MEMORY;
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
        return DST_ERROR_INVALID_ARG;
    }

    *dsd_output_len = 0;
    header = &decoder->header;
    samples_per_frame = DST_SAMPLES_PER_FRAME(decoder->sample_rate);
    channels = decoder->channels;
    dsd_size = decoder->input_capacity - 1;
    gb = &decoder->gb;
    ac = &decoder->ac;

    if (frame_size <= 1 || frame_size > decoder->input_capacity)
        return DST_ERROR_INVALID_DATA;

    if (!(dst_data[0] & 0x80)) {
        if ((dst_data[0] & 0x3F) || frame_size != decoder->input_capacity)
            return DST_ERROR_INVALID_DATA;
        memcpy(dsd_output, dst_data + 1, dsd_size);
        *dsd_output_len = dsd_size;
        return 0;
    }

    memcpy(decoder->input, dst_data, frame_size);
    memset(decoder->input + frame_size, 0, DST_INPUT_PADDING);

    if ((ret = dst_frame_header_read(&decoder->header, decoder->input, frame_size, channels)) < 0)
        return ret;
    if ((ret = build_filter(decoder->filter, &header->filters)) < 0)
        return ret;

    /* Arithmetic Coded Data (10.11) */

    if (init_get_bits8(gb, decoder->input, frame_size) < 0)
        return DST_ERROR_INVALID_DATA;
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
