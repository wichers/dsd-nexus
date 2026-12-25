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
 * @file test_dst_lanes.c
 * @brief SIMD decoding of frame groups, checked against the single-frame decoder
 */

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <setjmp.h>
#include <cmocka.h>

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include <libdst/decoder.h>
#include <libdst/decoder_batch.h>

#include "dst_encoder.h"
#include "dst_lanes_internal.h"

#define SAMPLE_RATE 2822400
#define SAMPLES     (DST_TEST_CHANNEL_BYTES * 8)
#define MAX_DSD     (DST_TEST_CHANNEL_BYTES * 6)

typedef struct {
    int filter[128];
    int prob[64];
    dst_test_params_t params;
} shape_t;

typedef struct {
    uint8_t dsd[MAX_DSD];
    uint8_t data[DST_TEST_MAX_FRAME + DST_INPUT_PADDING];
    size_t size;
} encoded_t;

static uint32_t s_random;

static uint32_t next_random(void)
{
    s_random ^= s_random << 13;
    s_random ^= s_random >> 17;
    s_random ^= s_random << 5;
    return s_random;
}

/* A smooth curve like those of commercial encoders. Short filters are steep and
 * end abruptly, which takes the kernels with extra 16-bit taps. */
static void smooth_shape(shape_t *shape, int channels, int length, int prob_length)
{
    const double period = 90.0 + next_random() % 40;
    const double decay = 0.008 + (next_random() % 8) / 1000.0;
    int i;

    for (i = 0; i < 128; i++)
        shape->filter[i] = (int)lrint((length > 4 ? 230.0 : 550.0) * exp(-decay * i) * sin(6.2831853 * (i + 3) / period) *
                                      (i > 120 ? (128 - i) / 8.0 : 1.0));
    for (i = 0; i < 64; i++)
        shape->prob[i] = 1 + (int)(60.0 / (1.0 + i * 0.4)) + (int)(next_random() % 4);
    /* The least likely residual consumes the most code */
    if (prob_length > 8)
        shape->prob[prob_length - 1] = 1;

    memset(&shape->params, 0, sizeof(shape->params));
    shape->params.channels = channels;
    shape->params.filter = shape->filter;
    shape->params.filter_length = length;
    shape->params.prob = shape->prob;
    shape->params.prob_length = prob_length;
    shape->params.method = -1;
    shape->params.half_prob = (int)(next_random() & 1);
    shape->params.separate_elements = (int)(next_random() & 1);
}

/* DSD that follows the predictor about as often as the probabilities promise */
static void encode_frame(const shape_t *shape, encoded_t *frame)
{
    const dst_test_params_t *p = &shape->params;
    int8_t history[6][128];
    int ch, i, j;

    for (ch = 0; ch < p->channels; ch++)
        for (j = 0; j < 128; j++)
            history[ch][127 - j] = (j & 1) ? 1 : -1;
    memset(frame->dsd, 0, sizeof(frame->dsd));
    for (i = 0; i < SAMPLES; i++) {
        for (ch = 0; ch < p->channels; ch++) {
            int predict = 0, index, bit;

            for (j = 0; j < p->filter_length; j++)
                predict += p->filter[j] * history[ch][(i - 1 - j) & 127];
            index = abs(predict) >> 3;
            if (index >= p->prob_length)
                index = p->prob_length - 1;
            bit = predict >= 0;
            if ((int)(next_random() >> 24) < p->prob[index])
                bit = !bit;
            history[ch][i & 127] = bit ? 1 : -1;
            frame->dsd[(i >> 3) * p->channels + ch] |= (uint8_t)(bit << (7 - (i & 7)));
        }
    }
    memset(frame->data, 0, sizeof(frame->data));
    frame->size = dst_test_encode(p, frame->dsd, frame->data, DST_TEST_MAX_FRAME);
    assert_true(frame->size > 0);
}

static int parse(const encoded_t *encoded, int channels, dst_frame_t *frame)
{
    frame->data = encoded->data;
    frame->size = (int)encoded->size;
    return dst_frame_header_read(&frame->header, encoded->data, frame->size, channels);
}

/* Decode one group with every variant this CPU can run */
static void check_group(const encoded_t *encoded, int channels,
                        const uint8_t *const expected[DST_LANES_MAX_WIDTH])
{
    const dst_lanes_impl_t *variants[2] = { dst_lanes_select(), NULL };
    const size_t dsd_size = (size_t)channels * DST_TEST_CHANNEL_BYTES;
    dst_frame_t *frames = calloc(DST_LANES_MAX_WIDTH, sizeof(*frames));
    const dst_frame_t *frame_list[DST_LANES_MAX_WIDTH];
    uint8_t *outputs[DST_LANES_MAX_WIDTH];
    int v, i;

    assert_non_null(frames);
#if DST_LANES_X86
    if (variants[0] == &dst_lanes_avx2)
        variants[1] = &dst_lanes_avx;
#endif
    for (i = 0; i < DST_LANES_MAX_WIDTH; i++) {
        assert_int_equal(parse(&encoded[i], channels, &frames[i]), 0);
        assert_true(dst_lanes_supports(&frames[i], channels, SAMPLES));
        frame_list[i] = &frames[i];
        outputs[i] = malloc(dsd_size);
        assert_non_null(outputs[i]);
    }
    for (v = 0; v < 2 && variants[v]; v++) {
        dst_lanes_t *lanes = variants[v]->create();

        assert_non_null(lanes);
        for (i = 0; i < DST_LANES_MAX_WIDTH; i++)
            memset(outputs[i], 0xEE, dsd_size);
        for (i = 0; i < DST_LANES_MAX_WIDTH; i += variants[v]->width)
            variants[v]->decode(lanes, channels, SAMPLES, frame_list + i, outputs + i);
        for (i = 0; i < DST_LANES_MAX_WIDTH; i++)
            assert_memory_equal(outputs[i], expected[i], dsd_size);
        variants[v]->destroy(lanes);
    }
    for (i = 0; i < DST_LANES_MAX_WIDTH; i++)
        free(outputs[i]);
    free(frames);
}

static void require_simd(void)
{
    if (!dst_lanes_select())
        skip();
}

/* Lanes with different filters, tables and flags share a group. Frames are
 * ordered by table length, so that the groups differ in their longest table. */
static void test_mixed_groups(void **state)
{
    static const int prob_lengths[] = { 1, 2, 3, 4, 5, 7, 8, 11, 16, 23, 37, 64 };
    enum { POOL = sizeof(prob_lengths) / sizeof(prob_lengths[0]) };
    encoded_t *pool = malloc(2 * POOL * sizeof(*pool));
    encoded_t *encoded = malloc(DST_LANES_MAX_WIDTH * sizeof(*encoded));
    const uint8_t *expected[DST_LANES_MAX_WIDTH];
    int channels, longest, with_short, i;
    (void)state;

    require_simd();
    assert_non_null(pool);
    assert_non_null(encoded);
    s_random = 2463534242u;
    for (channels = 2; channels <= 5; channels += 3) {
        for (i = 0; i < 2 * POOL; i++) {
            shape_t shape;

            smooth_shape(&shape, channels, i < POOL ? 128 : 4, prob_lengths[i % POOL]);
            encode_frame(&shape, &pool[i]);
        }
        for (longest = 0; longest < POOL; longest++) {
            for (with_short = 0; with_short < 2; with_short++) {
                for (i = 0; i < DST_LANES_MAX_WIDTH; i++) {
                    const int pick = i ? (int)(next_random() % (longest + 1)) : longest;

                    encoded[i] = pool[pick + (with_short && i % 3 == 0 ? POOL : 0)];
                    expected[i] = encoded[i].dsd;
                }
                check_group(encoded, channels, expected);
            }
        }
    }
    free(encoded);
    free(pool);
}

/* Damaged code decodes to noise, but to the same noise, and never overruns */
static void test_damaged_code_matches_single_decoder(void **state)
{
    encoded_t *pristine = malloc(4 * sizeof(*pristine));
    encoded_t *encoded = malloc(DST_LANES_MAX_WIDTH * sizeof(*encoded));
    uint8_t *outputs = malloc(DST_LANES_MAX_WIDTH * (size_t)MAX_DSD);
    const uint8_t *expected[DST_LANES_MAX_WIDTH];
    dst_decoder_t *decoder;
    int channels, i, k;
    (void)state;

    require_simd();
    assert_non_null(pristine);
    assert_non_null(encoded);
    assert_non_null(outputs);
    s_random = 88172645u;
    for (channels = 2; channels <= 6; channels += 2) {
        assert_int_equal(dst_decoder_init(&decoder, channels, SAMPLE_RATE), 0);
        for (i = 0; i < DST_LANES_MAX_WIDTH; i++) {
            dst_frame_t frame;
            shape_t shape;
            size_t code;
            int size;

            if (i < 4) {
                smooth_shape(&shape, channels, 128, 2 + 7 * i);
                encode_frame(&shape, &pristine[i]);
            }
            encoded[i] = pristine[i % 4];
            assert_int_equal(parse(&encoded[i], channels, &frame), 0);
            code = (size_t)frame.header.code_position / 8 + 1;
            for (k = 0; k < 20; k++)
                encoded[i].data[code + 2 + next_random() % (encoded[i].size - code - 2)] = (uint8_t)next_random();
            if (i % 3 == 0) {
                const size_t cut = code + 3 + next_random() % (encoded[i].size - code - 3);

                /* Reads past the padding would find ones */
                memset(encoded[i].data + cut, 0xFF, sizeof(encoded[i].data) - cut);
                encoded[i].size = cut;
            }
            /* From the third byte of the code: it cannot start with all ones */
            if (i % 5 == 0)
                memset(encoded[i].data + code + 2, 0xFF, encoded[i].size - code - 2);
            memset(encoded[i].data + encoded[i].size, 0, DST_INPUT_PADDING);
            expected[i] = outputs + (size_t)i * MAX_DSD;
            assert_int_equal(dst_decoder_decode(decoder, encoded[i].data, (int)encoded[i].size,
                                                outputs + (size_t)i * MAX_DSD, &size), 0);
        }
        dst_decoder_close(decoder);
        check_group(encoded, channels, expected);
    }
    free(outputs);
    free(encoded);
    free(pristine);
}

static void test_code_outside_range_is_not_eligible(void **state)
{
    encoded_t *encoded = malloc(sizeof(*encoded));
    dst_frame_t frame;
    shape_t shape;
    size_t code;
    (void)state;

    assert_non_null(encoded);
    s_random = 5u;
    smooth_shape(&shape, 2, 128, 8);
    encode_frame(&shape, encoded);
    assert_int_equal(parse(encoded, 2, &frame), 0);
    assert_true(dst_lanes_supports(&frame, 2, SAMPLES));
    code = (size_t)frame.header.code_position / 8;
    encoded->data[code] |= (uint8_t)(0xFF >> (frame.header.code_position & 7));
    encoded->data[code + 1] = encoded->data[code + 2] = 0xFF;
    assert_false(dst_lanes_supports(&frame, 2, SAMPLES));
    free(encoded);
}

static void test_rough_filters_are_not_eligible(void **state)
{
    encoded_t *encoded = malloc(sizeof(*encoded));
    dst_frame_t frame;
    shape_t shape;
    int i;
    (void)state;

    assert_non_null(encoded);
    s_random = 1u;
    smooth_shape(&shape, 2, 128, 8);
    for (i = 0; i < 128; i++)
        shape.filter[i] = (int)(next_random() % 61) - 30;
    encode_frame(&shape, encoded);
    assert_int_equal(parse(encoded, 2, &frame), 0);
    assert_false(dst_lanes_supports(&frame, 2, SAMPLES));
    free(encoded);
}

/* Every kind of frame in one batch, at sizes around the group width */
static void test_batch_mixes_all_frame_kinds(void **state)
{
    static const size_t counts[] = { 1, 5, 16, 31, 32, 33, 75 };
    enum { MAX_COUNT = 75, POOL = 8 };
    encoded_t *pool = malloc(POOL * sizeof(*pool));
    int channels;
    size_t c, i;
    (void)state;

    assert_non_null(pool);
    s_random = 362436069u;
    for (channels = 1; channels <= 6; channels++) {
        const size_t dsd_size = (size_t)channels * DST_TEST_CHANNEL_BYTES;
        dst_batch_decoder_t *batch = dst_batch_decoder_create(channels, 3);

        assert_non_null(batch);
        for (i = 0; i < POOL; i++) {
            shape_t shape;
            int k;

            smooth_shape(&shape, channels, 128, 1 + (int)(next_random() % 20));
            if (i == 1)
                for (k = 0; k < 128; k++)
                    shape.filter[k] = (int)(next_random() % 61) - 30;
            encode_frame(&shape, &pool[i]);
            if (i == 2)
                pool[i].size = dst_test_encode_raw(channels, pool[i].dsd, pool[i].data);
        }
        for (c = 0; c < sizeof(counts) / sizeof(counts[0]); c++) {
            const uint8_t *inputs[MAX_COUNT];
            uint8_t *outputs[MAX_COUNT];
            size_t input_sizes[MAX_COUNT], output_sizes[MAX_COUNT];
            const size_t count = counts[c];
            int ret, damaged = 0;

            for (i = 0; i < count; i++) {
                inputs[i] = pool[i % POOL].data;
                input_sizes[i] = pool[i % POOL].size;
                if (i % 13 == 4) {
                    input_sizes[i] = 1;
                    damaged = 1;
                }
                outputs[i] = malloc(dsd_size);
                assert_non_null(outputs[i]);
            }
            ret = dst_batch_decode(batch, inputs, input_sizes, outputs, output_sizes, count);
            assert_true(damaged ? ret < 0 : ret == 0);
            for (i = 0; i < count; i++) {
                if (i % 13 == 4) {
                    assert_int_equal(output_sizes[i], 0);
                } else {
                    assert_int_equal(output_sizes[i], dsd_size);
                    assert_memory_equal(outputs[i], pool[i % POOL].dsd, dsd_size);
                }
                free(outputs[i]);
            }
        }
        dst_batch_decoder_destroy(batch);
    }
    free(pool);
}

int main(void)
{
    const struct CMUnitTest tests[] = {
        cmocka_unit_test(test_mixed_groups),
        cmocka_unit_test(test_damaged_code_matches_single_decoder),
        cmocka_unit_test(test_code_outside_range_is_not_eligible),
        cmocka_unit_test(test_rough_filters_are_not_eligible),
        cmocka_unit_test(test_batch_mixes_all_frame_kinds),
    };
    return cmocka_run_group_tests(tests, NULL, NULL);
}
