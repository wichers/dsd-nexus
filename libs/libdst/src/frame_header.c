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
 * @file frame_header.c
 * @brief Parser for the header of a compressed DST frame
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#include "frame_header.h"

#include <libsautil/get_bits.h>
#include <libsautil/intmath.h>
#include <libsautil/log.h>

#include <string.h>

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
                    return DST_ERROR_INVALID_DATA;
            } else if (map[ch] > t->elements) {
                return DST_ERROR_INVALID_DATA;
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
            return DST_ERROR_INVALID_DATA;
    }
    zeros = MIN_CACHE_BITS - 1 - sa_log2(window);
    skip_bits(gb, zeros + 1);
    run += zeros;
    if (run > max_run)
        return DST_ERROR_INVALID_DATA;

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
                return DST_ERROR_INVALID_DATA;

            read_uncoded_coeff(gb, t->coeff[i], method + 1, coeff_bits, is_signed, offset);

            lsb_size = get_bits(gb, 3);
            for (j = method + 1; j < t->length[i]; j++) {
                int c, x = 0;
                for (k = 0; k < method + 1; k++)
                    x += code_pred_coeff[method][k] * t->coeff[i][j - k - 1];
                if (read_rice(gb, lsb_size, &c) < 0)
                    return DST_ERROR_INVALID_DATA;
                if (x >= 0)
                    c -= (x + 4) / 8;
                else
                    c += (-x + 3) / 8;
                if (c < min_coeff || c > max_coeff)
                    return DST_ERROR_INVALID_DATA;
                t->coeff[i][j] = c;
            }
        }
    }
    return 0;
}

int dst_frame_header_read(dst_frame_header_t *header, const uint8_t *frame, int size,
                          int channels)
{
    GetBitContext gb;
    int ch, ret, same_map;

    if (init_get_bits8(&gb, frame, size) < 0)
        return DST_ERROR_INVALID_DATA;
    skip_bits1(&gb);

    /* Segmentation (10.4, 10.5, 10.6): one segment shared by all channels */

    if (get_bits(&gb, 3) != 7) {
        sa_log(NULL, SA_LOG_WARNING, "dst: frames with several segments are not supported\n");
        return DST_ERROR_UNSUPPORTED;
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

    /* Encoders drop trailing zeros, even those of the tables: bits past the end read as zero */
    if (get_bits1(&gb))
        return DST_ERROR_INVALID_DATA;

    header->code_position = get_bits_count(&gb);
    return 0;
}
