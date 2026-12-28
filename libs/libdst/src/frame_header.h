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
 * @file frame_header.h
 * @brief Header of a compressed DST frame
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#ifndef DST_FRAME_HEADER_H
#define DST_FRAME_HEADER_H

#include <libdst/dst_error.h>

#include <stdint.h>

#define DST_MAX_CHANNELS 6
#define DST_MAX_ELEMENTS (2 * DST_MAX_CHANNELS)

/** Longest filter and longest probability table a frame can state */
#define DST_MAX_FILTER_LENGTH 128
#define DST_MAX_PROB_LENGTH 64

/** Zero bytes required after a frame: the bit readers load beyond its end */
#define DST_INPUT_PADDING 16

typedef struct dst_table_s {
    unsigned int elements;
    unsigned int length[DST_MAX_ELEMENTS];
    int coeff[DST_MAX_ELEMENTS][DST_MAX_FILTER_LENGTH];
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

/**
 * Parse the header of a compressed frame.
 *
 * @param frame  Frame data, followed by DST_INPUT_PADDING zero bytes
 * @return 0, or a DST_ERROR_* code if the frame is damaged or unsupported
 */
int dst_frame_header_read(dst_frame_header_t *header, const uint8_t *frame, int size,
                          int channels);

#endif /* DST_FRAME_HEADER_H */
