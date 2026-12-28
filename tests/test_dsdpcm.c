/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Sound quality, input limits and frame handling of the libdsdpcm API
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

#include <libdsdpcm/dsdpcm.h>

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <stddef.h>
#include <setjmp.h>
#include <cmocka.h>

#define DSD64      2822400u
#define FRAME_RATE 75u
#define FRAMES     3u
#define TWO_PI     6.283185307179586
#define TONE_LEVEL 0.5

static dsdpcm_decoder_t *create_decoder(void)
{
    dsdpcm_decoder_t *decoder = dsdpcm_create();
    assert_non_null(decoder);
    return decoder;
}

static uint8_t *make_dsd(size_t size)
{
    uint8_t *dsd = malloc(size);
    assert_non_null(dsd);
    uint32_t x = 1;
    for (size_t i = 0; i < size; i++) {
        x = x * 1664525u + 1013904223u;
        dsd[i] = (uint8_t)(x >> 24);
    }
    return dsd;
}

/** Several frames in one call give the same samples as one frame per call, and no more */
static void check_frames(dsdpcm_decoder_t *decoder, size_t channels, size_t dsd_rate,
                         size_t pcm_rate, dsdpcm_conv_type_t type, dsdpcm_precision_t precision)
{
    const size_t frame_bytes = dsd_rate / 8 / FRAME_RATE * channels;
    const size_t frame_samples = pcm_rate / FRAME_RATE * channels;
    const size_t sample_size = precision == DSDPCM_PRECISION_FP64 ? sizeof(double) : sizeof(float);
    uint8_t *dsd = make_dsd(FRAMES * frame_bytes);
    uint8_t *together = malloc(FRAMES * frame_samples * sample_size);
    uint8_t *single = malloc(FRAMES * frame_samples * sample_size);
    size_t samples;
    assert_non_null(together);
    assert_non_null(single);

    for (int pass = 0; pass < 2; pass++) {
        const size_t calls = pass == 0 ? 1 : FRAMES;
        const size_t call_bytes = FRAMES / calls * frame_bytes;
        const size_t call_samples = FRAMES / calls * frame_samples;
        uint8_t *out = pass == 0 ? together : single;

        assert_int_equal(dsdpcm_init(decoder, channels, FRAME_RATE, dsd_rate, pcm_rate, type,
                                     precision, NULL), DSDPCM_OK);
        for (size_t i = 0; i < calls; i++) {
            void *pcm = out + i * call_samples * sample_size;
            const uint8_t *in = dsd + i * call_bytes;
            samples = 0;
            assert_int_equal(precision == DSDPCM_PRECISION_FP64
                             ? dsdpcm_convert_fp64(decoder, in, call_bytes, pcm, &samples)
                             : dsdpcm_convert_fp32(decoder, in, call_bytes, pcm, &samples),
                             DSDPCM_OK);
            assert_int_equal(samples, call_samples);
        }
    }
    assert_memory_equal(together, single, FRAMES * frame_samples * sample_size);

    free(single);
    free(together);
    free(dsd);
}

static void test_several_frames_per_call(void **state)
{
    (void)state;
    static const size_t pcm_rates[] = {44100, 88200, 96000, 352800};
    dsdpcm_decoder_t *decoder = create_decoder();

    for (size_t i = 0; i < sizeof(pcm_rates) / sizeof(pcm_rates[0]); i++) {
        check_frames(decoder, 2, DSD64, pcm_rates[i], DSDPCM_CONV_MULTISTAGE,
                     DSDPCM_PRECISION_FP32);
        check_frames(decoder, 2, DSD64, pcm_rates[i], DSDPCM_CONV_MULTISTAGE,
                     DSDPCM_PRECISION_FP64);
    }
    check_frames(decoder, 6, DSD64, 88200, DSDPCM_CONV_DIRECT, DSDPCM_PRECISION_FP32);
    dsdpcm_destroy(decoder);
}

/** Tone of `periods` per frame in every channel, half as loud in each next channel */
static uint8_t *make_tone(size_t channels, size_t frames, unsigned periods)
{
    const size_t frame_bits = DSD64 / FRAME_RATE;
    uint8_t *dsd = calloc(frames * frame_bits / 8, channels);
    assert_non_null(dsd);

    for (size_t ch = 0; ch < channels; ch++) {
        const double level = TONE_LEVEL / (double)(1u << ch);
        double sum1 = 0.0, sum2 = 0.0, out = 1.0;
        for (size_t i = 0; i < frames * frame_bits; i++) {
            sum1 += level * sin(TWO_PI * periods * (double)(i % frame_bits) / frame_bits) - out;
            sum2 += sum1 - out;
            out = sum2 >= 0.0 ? 1.0 : -1.0;
            if (out > 0.0) {
                dsd[i / 8 * channels + ch] |= (uint8_t)(0x80u >> (i % 8));
            }
        }
    }
    return dsd;
}

/** A tone keeps its level, and little else comes out */
static void check_tone(dsdpcm_decoder_t *decoder, size_t pcm_rate, dsdpcm_conv_type_t type,
                       dsdpcm_precision_t precision)
{
    enum { CHANNELS = 2, PERIODS = 150 };
    const size_t frame_bytes = DSD64 / 8 / FRAME_RATE * CHANNELS;
    const size_t frame_samples = pcm_rate / FRAME_RATE;
    uint8_t *dsd = make_tone(CHANNELS, FRAMES, PERIODS);
    double *pcm = malloc(FRAMES * frame_samples * CHANNELS * sizeof(*pcm));
    float *pcm32 = malloc(FRAMES * frame_samples * CHANNELS * sizeof(*pcm32));
    size_t samples = 0;
    assert_non_null(pcm);
    assert_non_null(pcm32);

    assert_int_equal(dsdpcm_init(decoder, CHANNELS, FRAME_RATE, DSD64, pcm_rate, type, precision,
                                 NULL), DSDPCM_OK);
    if (precision == DSDPCM_PRECISION_FP64) {
        assert_int_equal(dsdpcm_convert_fp64(decoder, dsd, FRAMES * frame_bytes, pcm, &samples),
                         DSDPCM_OK);
    } else {
        assert_int_equal(dsdpcm_convert_fp32(decoder, dsd, FRAMES * frame_bytes, pcm32, &samples),
                         DSDPCM_OK);
        for (size_t i = 0; i < samples; i++) {
            pcm[i] = pcm32[i];
        }
    }
    assert_int_equal(samples, FRAMES * frame_samples * CHANNELS);

    for (size_t ch = 0; ch < CHANNELS; ch++) {
        const double level = TONE_LEVEL / (double)(1u << ch);
        /* The filters have settled after the first frame */
        const double *x = pcm + frame_samples * CHANNELS + ch;
        const size_t count = (FRAMES - 1) * frame_samples;
        double re = 0.0, im = 0.0, power = 0.0;

        for (size_t i = 0; i < count; i++) {
            const double angle = TWO_PI * PERIODS * (double)(i % frame_samples) / frame_samples;
            re += x[i * CHANNELS] * cos(angle) * 2.0 / count;
            im += x[i * CHANNELS] * sin(angle) * 2.0 / count;
            power += x[i * CHANNELS] * x[i * CHANNELS] * 2.0 / count;
        }
        const double tone = re * re + im * im;
        assert_true(fabs(sqrt(tone) / level - 1.0) < 0.01);
        assert_true((power - tone) / tone < 0.001);
    }

    free(pcm32);
    free(pcm);
    free(dsd);
}

static void test_tone_is_undistorted(void **state)
{
    (void)state;
    static const size_t pcm_rates[] = {44100, 48000, 88200, 96000, 176400};
    dsdpcm_decoder_t *decoder = create_decoder();

    for (size_t i = 0; i < sizeof(pcm_rates) / sizeof(pcm_rates[0]); i++) {
        check_tone(decoder, pcm_rates[i], DSDPCM_CONV_MULTISTAGE, DSDPCM_PRECISION_FP32);
        check_tone(decoder, pcm_rates[i], DSDPCM_CONV_DIRECT, DSDPCM_PRECISION_FP32);
        check_tone(decoder, pcm_rates[i], DSDPCM_CONV_MULTISTAGE, DSDPCM_PRECISION_FP64);
    }
    dsdpcm_destroy(decoder);
}

static void test_partial_frame_is_rejected(void **state)
{
    (void)state;
    const size_t frame_bytes = DSD64 / 8 / FRAME_RATE * 2;
    dsdpcm_decoder_t *decoder = create_decoder();
    uint8_t *dsd = make_dsd(2 * frame_bytes);
    float *pcm = malloc(2 * 1176 * 2 * sizeof(*pcm));
    size_t samples = 0;
    assert_non_null(pcm);

    assert_int_equal(dsdpcm_convert_fp32(decoder, dsd, frame_bytes, pcm, &samples),
                     DSDPCM_ERR_NOT_INITIALIZED);
    assert_int_equal(dsdpcm_init(decoder, 2, FRAME_RATE, DSD64, 88200, DSDPCM_CONV_MULTISTAGE,
                                 DSDPCM_PRECISION_FP32, NULL), DSDPCM_OK);
    assert_int_equal(dsdpcm_convert_fp32(decoder, dsd, frame_bytes - 2, pcm, &samples),
                     DSDPCM_ERR_INVALID_PARAM);
    assert_int_equal(dsdpcm_convert_fp32(decoder, dsd, frame_bytes + 2, pcm, &samples),
                     DSDPCM_ERR_INVALID_PARAM);
    assert_int_equal(dsdpcm_convert_fp32(decoder, dsd, 0, pcm, &samples), DSDPCM_OK);
    assert_int_equal(samples, 0);

    free(pcm);
    free(dsd);
    dsdpcm_destroy(decoder);
}

static void test_unsupported_rates_are_rejected(void **state)
{
    (void)state;
    static const struct {
        size_t frame_rate, dsd_rate, pcm_rate;
    } cases[] = {
        {75, 3072000, 96000},       /* 48 kHz based DSD */
        {75, DSD64, 705600},        /* less than 8 DSD samples per PCM sample */
        {75, DSD64, 2 * DSD64},
        {75, DSD64, 50000},
        {75, DSD64, 88201},
        {77, DSD64, 88200},         /* frames of a fractional size */
        {DSD64, DSD64, 88200},
        {44100, DSD64, 44100},      /* frame shorter than the filter */
    };
    dsdpcm_decoder_t *decoder = create_decoder();

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        assert_int_equal(dsdpcm_init(decoder, 2, cases[i].frame_rate, cases[i].dsd_rate,
                                     cases[i].pcm_rate, DSDPCM_CONV_MULTISTAGE,
                                     DSDPCM_PRECISION_FP32, NULL), DSDPCM_ERR_UNSUPPORTED);
        assert_false(dsdpcm_is_initialized(decoder));
    }
    dsdpcm_destroy(decoder);
}

static void test_user_filter(void **state)
{
    (void)state;
    enum { TAPS = 64 };
    const size_t frame_bytes = DSD64 / 8 / FRAME_RATE;
    double taps[TAPS];
    double pcm[1176];
    size_t samples = 0;
    uint8_t *dsd = malloc(frame_bytes);
    dsdpcm_decoder_t *decoder = create_decoder();
    dsdpcm_fir_t *fir = dsdpcm_fir_create();
    assert_non_null(dsd);
    assert_non_null(fir);
    for (size_t i = 0; i < TAPS; i++) {
        taps[i] = 1.0 / TAPS;
    }
    memset(dsd, 0xFF, frame_bytes);

    assert_int_equal(dsdpcm_init(decoder, 1, FRAME_RATE, DSD64, 88200, DSDPCM_CONV_USER,
                                 DSDPCM_PRECISION_FP64, fir), DSDPCM_ERR_FIR_REQUIRED);

    assert_int_equal(dsdpcm_fir_set_coefficients(fir, taps, TAPS, DSDPCM_DECIMATION_32),
                     DSDPCM_OK);
    assert_int_equal(dsdpcm_init(decoder, 1, FRAME_RATE, DSD64, 88200, DSDPCM_CONV_USER,
                                 DSDPCM_PRECISION_FP64, fir), DSDPCM_OK);
    assert_int_equal(dsdpcm_convert_fp64(decoder, dsd, frame_bytes, pcm, &samples), DSDPCM_OK);
    assert_int_equal(samples, 1176);
    assert_true(pcm[1175] > 0.0);

    /* A filter longer than a frame needs more history than there is */
    double long_taps[8 * 64] = {0};
    assert_int_equal(dsdpcm_fir_set_coefficients(fir, long_taps, 8 * 64, DSDPCM_DECIMATION_32),
                     DSDPCM_OK);
    assert_int_equal(dsdpcm_init(decoder, 1, 11025, DSD64, 88200, DSDPCM_CONV_USER,
                                 DSDPCM_PRECISION_FP64, fir), DSDPCM_ERR_UNSUPPORTED);

    dsdpcm_fir_destroy(fir);
    dsdpcm_destroy(decoder);
    free(dsd);
}

static void test_unknown_conversion_is_rejected(void **state)
{
    (void)state;
    dsdpcm_decoder_t *decoder = create_decoder();

    for (int type = -2; type <= 4; type++) {
        if (type >= DSDPCM_CONV_MULTISTAGE && type <= DSDPCM_CONV_USER) {
            continue;
        }
        assert_int_equal(dsdpcm_init(decoder, 2, FRAME_RATE, DSD64, 88200, (dsdpcm_conv_type_t)type,
                                     DSDPCM_PRECISION_FP32, NULL), DSDPCM_ERR_INVALID_PARAM);
    }
    dsdpcm_destroy(decoder);
}

#define FIR_FILE "test_dsdpcm_filter.txt"

static int load_text(dsdpcm_fir_t *fir, const char *text)
{
    FILE *file = fopen(FIR_FILE, "wb");

    assert_non_null(file);
    assert_true(fputs(text, file) >= 0);
    assert_int_equal(fclose(file), 0);
    int ret = dsdpcm_fir_load(fir, FIR_FILE);
    remove(FIR_FILE);
    return ret;
}

static void test_filter_files_round_trip(void **state)
{
    (void)state;
    double taps[] = { 1.0, -0.1, 1e-310, 0.0, 1.0 / 3.0 }; /* 1e-310 is subnormal */
    char name[1200];
    dsdpcm_fir_t *fir = dsdpcm_fir_create();
    dsdpcm_fir_t *loaded = dsdpcm_fir_create();

    memset(name, 'n', sizeof(name) - 1);
    name[sizeof(name) - 1] = '\0';
    assert_int_equal(dsdpcm_fir_set_coefficients(fir, taps, 5, DSDPCM_DECIMATION_16), DSDPCM_OK);
    fir->name = name;
    for (int binary = 0; binary < 2; binary++) {
        assert_int_equal(dsdpcm_fir_save(fir, FIR_FILE, binary), DSDPCM_OK);
        assert_int_equal(dsdpcm_fir_load(loaded, FIR_FILE), DSDPCM_OK);
        assert_int_equal(loaded->count, 5);
        assert_memory_equal(loaded->coefficients, taps, sizeof(taps));
        assert_int_equal(loaded->decimation, DSDPCM_DECIMATION_16);
    }
    remove(FIR_FILE);
    fir->name = NULL;
    dsdpcm_fir_destroy(fir);
    dsdpcm_fir_destroy(loaded);
}

static void test_damaged_filter_files_are_refused(void **state)
{
    (void)state;
    dsdpcm_fir_t *fir = dsdpcm_fir_create();

    assert_int_equal(load_text(fir, "\xEF\xBB\xBF# Count: 2\r\n\r\n 0.5 \r\n-1e-3"), DSDPCM_OK);
    assert_int_equal(fir->count, 2);

    assert_int_equal(load_text(fir, "0.5\n0,123\n"), DSDPCM_ERR_FILE_FORMAT);
    assert_int_equal(load_text(fir, "0.5\nx\n"), DSDPCM_ERR_FILE_FORMAT);
    assert_int_equal(load_text(fir, "0.5\n1e999\n"), DSDPCM_ERR_FILE_FORMAT);
    assert_int_equal(load_text(fir, "# Count: 3\n0.5\n0.5\n"), DSDPCM_ERR_FILE_FORMAT);

    /* The filter that was loaded before stays */
    assert_int_equal(fir->count, 2);
    dsdpcm_fir_destroy(fir);
}

#ifdef __linux__
static void test_filter_on_a_full_disk(void **state)
{
    (void)state;
    double taps[] = { 0.5, 0.5 };
    dsdpcm_fir_t *fir = dsdpcm_fir_create();

    assert_int_equal(dsdpcm_fir_set_coefficients(fir, taps, 2, DSDPCM_DECIMATION_8), DSDPCM_OK);
    assert_int_equal(dsdpcm_fir_save(fir, "/dev/full", 0), DSDPCM_ERR_FILE_WRITE);
    assert_int_equal(dsdpcm_fir_save(fir, "/dev/full", 1), DSDPCM_ERR_FILE_WRITE);
    dsdpcm_fir_destroy(fir);
}
#endif

int main(void)
{
    const struct CMUnitTest tests[] = {
        cmocka_unit_test(test_tone_is_undistorted),
        cmocka_unit_test(test_several_frames_per_call),
        cmocka_unit_test(test_partial_frame_is_rejected),
        cmocka_unit_test(test_unsupported_rates_are_rejected),
        cmocka_unit_test(test_user_filter),
        cmocka_unit_test(test_unknown_conversion_is_rejected),
        cmocka_unit_test(test_filter_files_round_trip),
        cmocka_unit_test(test_damaged_filter_files_are_refused),
#ifdef __linux__
        cmocka_unit_test(test_filter_on_a_full_disk),
#endif
    };

    return cmocka_run_group_tests_name("dsdpcm", tests, NULL, NULL);
}
