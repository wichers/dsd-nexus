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

/**
 * @file dst_encoder.h
 * @brief Minimal DST encoder for lossless round-trip tests
 */

#ifndef TESTS_DST_ENCODER_H
#define TESTS_DST_ENCODER_H

#include <stddef.h>
#include <stdint.h>

#define DST_TEST_CHANNEL_BYTES 4704     /* DSD bytes per channel in one frame */
#define DST_TEST_MAX_FRAME     (DST_TEST_CHANNEL_BYTES * 6 + 1)

typedef struct dst_test_params_s {
    int channels;
    int filter_length;          /* 1 to 128 */
    const int *filter;          /* Coefficients, -256 to 255 */
    int prob_length;            /* 1 to 64 */
    const int *prob;            /* Probabilities, 1 to 128 */
    int method;                 /* Coefficient prediction method 0 to 2, or -1 for uncoded */
    int lsb_size;               /* Low bits of the Rice codes */
    int half_prob;
    int separate_elements;      /* Give each channel its own copy of the tables */
} dst_test_params_t;

/** Parameters that compress dst_test_signal() well */
void dst_test_default_params(dst_test_params_t *params, int channels);

/** Fill one frame of byte-interleaved DSD that differs per seed */
void dst_test_signal(uint8_t *dsd, int channels, unsigned int seed);

/**
 * Encode one frame of byte-interleaved DSD.
 *
 * @return Frame size in bytes, or 0 if it does not fit in capacity
 */
size_t dst_test_encode(const dst_test_params_t *params, const uint8_t *dsd,
                       uint8_t *out, size_t capacity);

/** Write an uncompressed DST frame; returns its size */
size_t dst_test_encode_raw(int channels, const uint8_t *dsd, uint8_t *out);

/** Longest run of zeros the last dst_test_encode() call wrote in a Rice code */
int dst_test_longest_run(void);

#endif /* TESTS_DST_ENCODER_H */
