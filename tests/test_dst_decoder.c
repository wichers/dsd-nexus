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
 * @file test_dst_decoder.c
 * @brief DST decoding: lossless round trips, damaged frames and batches
 */

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <setjmp.h>
#include <cmocka.h>

#include <limits.h>
#include <stdlib.h>
#include <string.h>

#include <libdst/decoder.h>
#include <libdst/decoder_batch.h>
#include <libsautil/mem.h>

#include "dst_encoder.h"

#define SAMPLE_RATE 2822400
#define MAX_DSD     (DST_TEST_CHANNEL_BYTES * 6)
#define BATCH       200

static uint8_t s_dsd[MAX_DSD];
static uint8_t s_out[MAX_DSD];
static uint8_t s_frame[DST_TEST_MAX_FRAME];

/* Decode from a heap block of exactly the frame size, so ASan sees over-reads */
static int decode(int channels, const uint8_t *frame, size_t size, int *out_len)
{
    dst_decoder_t *decoder = NULL;
    uint8_t *exact = malloc(size);
    int ret;

    assert_non_null(exact);
    memcpy(exact, frame, size);
    memset(s_out, 0xEE, sizeof(s_out));
    assert_int_equal(dst_decoder_init(&decoder, channels, SAMPLE_RATE), 0);
    ret = dst_decoder_decode(decoder, exact, (int)size, s_out, out_len);
    dst_decoder_close(decoder);
    free(exact);
    return ret;
}

static void assert_round_trip(const dst_test_params_t *params, unsigned int seed)
{
    const size_t dsd_size = (size_t)params->channels * DST_TEST_CHANNEL_BYTES;
    int out_len = -1;
    size_t size;

    dst_test_signal(s_dsd, params->channels, seed);
    size = dst_test_encode(params, s_dsd, s_frame, sizeof(s_frame));
    assert_true(size > 0);
    assert_true(size <= dsd_size + 1);

    assert_int_equal(decode(params->channels, s_frame, size, &out_len), 0);
    assert_int_equal(out_len, dsd_size);
    assert_memory_equal(s_out, s_dsd, dsd_size);
}

static void test_round_trip_all_channel_counts(void **state)
{
    dst_test_params_t params;
    int channels, variant;
    (void)state;

    for (channels = 1; channels <= 6; channels++) {
        for (variant = 0; variant < 4; variant++) {
            dst_test_default_params(&params, channels);
            params.half_prob = variant & 1;
            params.separate_elements = variant >> 1;
            assert_round_trip(&params, (unsigned int)(channels * 10 + variant));
        }
    }
}

static void test_round_trip_full_length_filter(void **state)
{
    dst_test_params_t params;
    int filter[128];
    int i;
    (void)state;

    for (i = 0; i < 128; i++)
        filter[i] = (i % 8 == 7) ? 40 : (i * 37 % 11) - 5;
    dst_test_default_params(&params, 2);
    params.filter = filter;
    params.filter_length = 128;
    assert_round_trip(&params, 7);
}

static void test_coded_coefficients(void **state)
{
    dst_test_params_t params;
    int method, lsb_size;
    (void)state;

    for (method = 0; method < 3; method++) {
        for (lsb_size = 0; lsb_size < 7; lsb_size += 2) {
            dst_test_default_params(&params, 2);
            params.method = method;
            params.lsb_size = lsb_size;
            assert_round_trip(&params, (unsigned int)(method * 8 + lsb_size));
        }
    }
}

/* Runs around and beyond the width of the bit reader's cache */
static void test_long_rice_codes(void **state)
{
    dst_test_params_t params;
    int filter[16];
    int run;
    (void)state;

    /* Each length also puts the following codes at another bit offset */
    for (run = 20; run <= 60; run++) {
        memset(filter, 0, sizeof(filter));
        filter[2] = -run;
        filter[7] = 200;
        dst_test_default_params(&params, 1);
        params.filter = filter;
        params.method = 0;
        params.lsb_size = 0;
        assert_round_trip(&params, (unsigned int)run);
        assert_true(dst_test_longest_run() >= run);
    }
}

static void test_uncompressed_frame(void **state)
{
    int channels;
    (void)state;

    for (channels = 1; channels <= 6; channels++) {
        const size_t dsd_size = (size_t)channels * DST_TEST_CHANNEL_BYTES;
        int out_len = -1;
        size_t size;

        dst_test_signal(s_dsd, channels, 3);
        size = dst_test_encode_raw(channels, s_dsd, s_frame);
        assert_int_equal(decode(channels, s_frame, size, &out_len), 0);
        assert_int_equal(out_len, dsd_size);
        assert_memory_equal(s_out, s_dsd, dsd_size);

        assert_int_equal(decode(channels, s_frame, size - 1, &out_len), DST_ERROR_INVALID_DATA);
        assert_int_equal(out_len, 0);
    }
}

/* Encoders drop trailing zeros, which leaves less than a full code register */
static void test_shortest_silence_frame(void **state)
{
    static const uint8_t frame[] = { 0xFF, 0x02, 0x00, 0xC0, 0x41, 0x80, 0x05, 0x6E };
    int out_len = -1;
    (void)state;

    assert_int_equal(decode(2, frame, sizeof(frame), &out_len), 0);
    assert_int_equal(out_len, 2 * DST_TEST_CHANNEL_BYTES);
}

/* The dropped zeros can include the end of the probability table */
static void test_silence_frame_with_cut_table(void **state)
{
    static const uint8_t frame[] = { 0xFF, 0x06, 0x00, 0x80, 0x00, 0x10, 0x10, 0x60, 0x01 };
    int out_len = -1, i;
    (void)state;

    assert_int_equal(decode(2, frame, sizeof(frame), &out_len), 0);
    assert_int_equal(out_len, 2 * DST_TEST_CHANNEL_BYTES);
    for (i = 0; i < out_len; i++)
        assert_int_equal(s_out[i], 0x5A);
}

static void test_damaged_frames_fail_cleanly(void **state)
{
    dst_test_params_t params;
    uint8_t damaged[DST_TEST_MAX_FRAME];
    uint32_t x = 12345;
    size_t size, cut;
    int out_len, i, k;
    (void)state;

    dst_test_default_params(&params, 6);
    params.method = 2;
    params.lsb_size = 3;
    params.separate_elements = 1;
    dst_test_signal(s_dsd, 6, 9);
    size = dst_test_encode(&params, s_dsd, s_frame, sizeof(s_frame));
    assert_true(size > 0);

    for (cut = 1; cut < 160; cut += 3) {
        if (decode(6, s_frame, cut, &out_len) != 0)
            assert_int_equal(out_len, 0);
    }
    for (i = 0; i < 100; i++) {
        memcpy(damaged, s_frame, size);
        for (k = 0; k < 4; k++) {
            x = x * 1664525u + 1013904223u;
            damaged[(x >> 8) % 128] ^= (uint8_t)(1 << (x >> 29));
        }
        if (decode(6, damaged, size, &out_len) != 0)
            assert_int_equal(out_len, 0);
    }

    memset(damaged, 0xFF, sizeof(damaged));
    assert_int_equal(decode(2, damaged, sizeof(damaged), &out_len), DST_ERROR_INVALID_DATA);

    /* The start of a frame with several segments */
    damaged[0] = 0x80;
    assert_int_equal(decode(2, damaged, 1000, &out_len), DST_ERROR_UNSUPPORTED);
}

static void test_unsupported_formats_rejected(void **state)
{
    dst_decoder_t *decoder = NULL;
    (void)state;

    assert_int_equal(dst_decoder_init(&decoder, 0, SAMPLE_RATE), DST_ERROR_INVALID_ARG);
    assert_int_equal(dst_decoder_init(&decoder, 7, SAMPLE_RATE), DST_ERROR_INVALID_ARG);
    assert_int_equal(dst_decoder_init(&decoder, 2, 0), DST_ERROR_INVALID_ARG);
    sa_max_alloc(100);
    int error = dst_decoder_init(&decoder, 2, SAMPLE_RATE);
    sa_max_alloc(INT_MAX);
    assert_int_equal(error, DST_ERROR_OUT_OF_MEMORY);
    assert_null(decoder);
    assert_null(dst_batch_decoder_create(7, 2));
}

/* Decodes with at most max_alloc bytes for each allocation of the library */
static void check_batch(size_t max_alloc)
{
    const size_t dsd_size = 5 * DST_TEST_CHANNEL_BYTES;
    dst_test_params_t params;
    dst_batch_decoder_t *batch = dst_batch_decoder_create(5, 4);
    uint8_t *signals = malloc(BATCH * dsd_size);
    int round, i;

    assert_non_null(batch);
    assert_non_null(signals);
    dst_test_default_params(&params, 5);

    for (round = 0; round < 3; round++) {
        const uint8_t *inputs[BATCH];
        uint8_t *outputs[BATCH];
        size_t input_sizes[BATCH], output_sizes[BATCH];

        for (i = 0; i < BATCH; i++) {
            uint8_t *dsd = signals + (size_t)i * dsd_size;
            uint8_t *frame = malloc(DST_TEST_MAX_FRAME);

            outputs[i] = malloc(dsd_size);
            assert_non_null(frame);
            assert_non_null(outputs[i]);
            dst_test_signal(dsd, 5, (unsigned int)i);
            input_sizes[i] = (i % 32 == 0)
                ? dst_test_encode(&params, dsd, frame, DST_TEST_MAX_FRAME)
                : dst_test_encode_raw(5, dsd, frame);
            assert_true(input_sizes[i] > 0);
            if (i % 7 == 3)
                input_sizes[i] = 1;
            inputs[i] = frame;
        }

        sa_max_alloc(max_alloc);
        int error = dst_batch_decode(batch, inputs, input_sizes, outputs, output_sizes, BATCH);
        sa_max_alloc(INT_MAX);
        assert_int_equal(error, DST_ERROR_INVALID_DATA);

        for (i = 0; i < BATCH; i++) {
            if (i % 7 == 3) {
                assert_int_equal(output_sizes[i], 0);
            } else {
                assert_int_equal(output_sizes[i], dsd_size);
                assert_memory_equal(outputs[i], signals + (size_t)i * dsd_size, dsd_size);
            }
            free((void *)inputs[i]);
            free(outputs[i]);
        }
    }

    free(signals);
    dst_batch_decoder_destroy(batch);
}

/* A damaged frame must not disturb its neighbours or outlive the call */
static void test_batch_with_damaged_frames(void **state)
{
    (void)state;
    check_batch(INT_MAX);
}

/* Low memory makes decoding slower, it does not cost frames */
static void test_batch_without_memory(void **state)
{
    (void)state;
    check_batch(1024); /* too little for the decoder of another thread */
    check_batch(1);    /* too little for a job in the queue */
}

int main(void)
{
    const struct CMUnitTest tests[] = {
        cmocka_unit_test(test_round_trip_all_channel_counts),
        cmocka_unit_test(test_round_trip_full_length_filter),
        cmocka_unit_test(test_coded_coefficients),
        cmocka_unit_test(test_long_rice_codes),
        cmocka_unit_test(test_uncompressed_frame),
        cmocka_unit_test(test_shortest_silence_frame),
        cmocka_unit_test(test_silence_frame_with_cut_table),
        cmocka_unit_test(test_damaged_frames_fail_cleanly),
        cmocka_unit_test(test_unsupported_formats_rejected),
        cmocka_unit_test(test_batch_with_damaged_frames),
        cmocka_unit_test(test_batch_without_memory),
    };
    return cmocka_run_group_tests(tests, NULL, NULL);
}
