/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief PCM output of libdsdpipe: volume, integer samples, precision and WAV headers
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

#include "dsdpipe_fixtures.h"
#include "dsdpipe_internal.h"
#include "pcm_samples.h"

#include <libdsdpcm/dsdpcm.h>
#include <libdsdpipe/dsdpipe.h>

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <setjmp.h>
#include <cmocka.h>

#define PCM_RATE (DSD64_RATE / 32)

static uint32_t get_le(const uint8_t *data, int bytes)
{
    uint32_t value = 0;
    for (int i = bytes; i > 0; i--) {
        value = value << 8 | data[i - 1];
    }
    return value;
}

static dsdpipe_t *open_noise(uint16_t channels, uint32_t frames)
{
    const size_t size = frames * dsd_frame_bytes(DSD64_RATE, channels);
    uint8_t *dsd = make_noise(size, channels);
    write_dsf("in.dsf", DSD64_RATE, channels, dsd, size, NULL, 0);
    free(dsd);

    dsdpipe_t *pipe = dsdpipe_create();
    assert_non_null(pipe);
    dsdpipe_set_track_filename_format(pipe, DSDPIPE_TRACK_NUM_ONLY);
    dsdpipe_set_pcm_volume(pipe, 0.0);
    assert_int_equal(dsdpipe_set_source_dsf(pipe, "in.dsf"), DSDPIPE_OK);
    return pipe;
}

static dsdpipe_buffer_t make_buffer(void *samples, size_t size, dsdpipe_audio_format_t type)
{
    return (dsdpipe_buffer_t){
        .data = samples, .size = size, .capacity = size,
        .format = {.type = type, .bits_per_sample = type == DSDPIPE_FORMAT_PCM_FLOAT64 ? 64 : 32}
    };
}

static void test_24_bit_samples_are_rounded_and_limited(void **state)
{
    (void)state;
    const double step = 1.0 / 8388607.0;
    double doubles[] = {
        0.0, 0.4 * step, 0.6 * step, -0.4 * step, -0.6 * step, 1000.6 * step, 1.0, 1.5, -1.5
    };
    const int32_t expected[] = {0, 0, 1, 0, -1, 1001, 8388607, 8388607, -8388608};
    enum { COUNT = sizeof(expected) / sizeof(expected[0]) };
    float floats[COUNT];
    int32_t out[COUNT];
    dsdpipe_dither_t dither = {0};

    dsdpipe_buffer_t pcm = make_buffer(doubles, sizeof(doubles), DSDPIPE_FORMAT_PCM_FLOAT64);
    assert_int_equal(dsdpipe_pcm_sample_count(&pcm), COUNT);
    dsdpipe_pcm_to_integers(&pcm, out, 24, &dither);
    assert_memory_equal(out, expected, sizeof(expected));

    for (int i = 0; i < COUNT; i++) {
        floats[i] = (float)doubles[i];
    }
    pcm = make_buffer(floats, sizeof(floats), DSDPIPE_FORMAT_PCM_FLOAT32);
    assert_int_equal(dsdpipe_pcm_sample_count(&pcm), COUNT);
    dsdpipe_pcm_to_integers(&pcm, out, 24, &dither);
    assert_memory_equal(out, expected, sizeof(expected));
}

/** Levels between two 16-bit values survive as an average, with noise that does not depend on them */
static void test_16_bit_samples_have_dither(void **state)
{
    (void)state;
    enum { COUNT = 100000 };
    float *samples = malloc(COUNT * sizeof(*samples));
    int32_t *out = malloc(COUNT * sizeof(*out));
    int32_t *again = malloc(COUNT * sizeof(*again));
    assert_non_null(samples);
    assert_non_null(out);
    assert_non_null(again);
    const dsdpipe_buffer_t pcm = make_buffer(samples, COUNT * sizeof(*samples),
                                             DSDPIPE_FORMAT_PCM_FLOAT32);

    for (int level = -4; level <= 4; level++) {
        const double value = level / 4.0;
        dsdpipe_dither_t dither = {0};
        double sum = 0.0;
        double power = 0.0;

        for (int i = 0; i < COUNT; i++) {
            samples[i] = (float)(value / 32767.0);
        }
        dsdpipe_pcm_to_integers(&pcm, out, 16, &dither);
        for (int i = 0; i < COUNT; i++) {
            sum += out[i];
            power += (out[i] - value) * (out[i] - value);
        }
        assert_float_equal(sum / COUNT, value, 0.02);
        /* A twelfth for the rounding and two for the noise */
        assert_float_equal(power / COUNT, 0.25, 0.02);

        dither = (dsdpipe_dither_t){0};
        dsdpipe_pcm_to_integers(&pcm, again, 16, &dither);
        assert_memory_equal(again, out, COUNT * sizeof(*out));
    }

    samples[0] = 2.0f;
    samples[1] = -2.0f;
    dsdpipe_dither_t dither = {0};
    dsdpipe_pcm_to_integers(&pcm, out, 16, &dither);
    assert_int_equal(out[0], 32767);
    assert_int_equal(out[1], -32768);
    free(samples);
    free(out);
    free(again);
}

static void test_every_bit_depth_has_the_same_level(void **state)
{
    (void)state;
    const uint32_t frames = 3;
    const size_t samples = frames * PCM_RATE / FRAME_RATE * 2;

    dsdpipe_t *pipe = open_noise(2, frames);
    assert_int_equal(dsdpipe_add_sink_wav(pipe, "out16", 16, 0), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_wav(pipe, "out24", 24, 0), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_wav(pipe, "out32", 32, 0), DSDPIPE_OK);
    assert_int_equal(dsdpipe_run(pipe), DSDPIPE_OK);
    dsdpipe_destroy(pipe);

    wav_file_t wav16 = read_wav("out16/01.wav");
    wav_file_t wav24 = read_wav("out24/01.wav");
    wav_file_t wav32 = read_wav("out32/01.wav");
    assert_int_equal(wav16.size, samples * 2);
    assert_int_equal(wav24.size, samples * 3);
    assert_int_equal(wav32.size, samples * 4);
    for (size_t i = 0; i < samples; i++) {
        float value;
        memcpy(&value, wav32.data + 4 * i, sizeof(value));
        const double limited = value > 1.0f ? 1.0 : value < -1.0f ? -1.0 : value;
        assert_float_equal((int16_t)get_le(wav16.data + 2 * i, 2) / 32767.0, limited,
                           1.6 / 32767.0);
        assert_float_equal((int32_t)(get_le(wav24.data + 3 * i, 3) << 8) / 256 / 8388607.0,
                           limited, 1.1 / 8388607.0);
    }
    free_wav(&wav16);
    free_wav(&wav24);
    free_wav(&wav32);
}

static void test_high_quality_has_double_precision(void **state)
{
    (void)state;
    const uint32_t frames = 2;
    const size_t frame_bytes = dsd_frame_bytes(DSD64_RATE, 2);
    const size_t frame_samples = PCM_RATE / FRAME_RATE * 2;
    double *expected = malloc((frames + 2) * frame_samples * sizeof(*expected));
    uint8_t *dsd = make_noise(frames * frame_bytes, 2);
    uint8_t *padded = malloc((frames + 2) * frame_bytes);
    dsdpcm_decoder_t *decoder = dsdpcm_create();
    double delay = 0.0;
    size_t count = 0;
    assert_non_null(expected);
    assert_non_null(padded);
    assert_non_null(decoder);

    memset(padded, 0x69, (frames + 2) * frame_bytes);
    memcpy(padded + frame_bytes, dsd, frames * frame_bytes);
    assert_int_equal(dsdpcm_init_multistage(decoder, 2, FRAME_RATE, DSD64_RATE, PCM_RATE,
                                            DSDPCM_PRECISION_FP64), DSDPCM_OK);
    assert_int_equal(dsdpcm_get_delay(decoder, &delay), DSDPCM_OK);
    assert_int_equal(dsdpcm_convert_fp64(decoder, padded, (frames + 2) * frame_bytes, expected,
                                         &count), DSDPCM_OK);

    dsdpipe_t *pipe = open_noise(2, frames);
    assert_int_equal(dsdpipe_set_pcm_quality(pipe, DSDPIPE_PCM_QUALITY_HIGH), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_wav(pipe, "out", 24, 0), DSDPIPE_OK);
    assert_int_equal(dsdpipe_run(pipe), DSDPIPE_OK);
    dsdpipe_destroy(pipe);

    int32_t *integers = malloc(frames * frame_samples * sizeof(*integers));
    assert_non_null(integers);
    const dsdpipe_buffer_t pcm = make_buffer(expected + frame_samples + (size_t)(delay + 0.5) * 2,
                                             frames * frame_samples * sizeof(*expected),
                                             DSDPIPE_FORMAT_PCM_FLOAT64);
    dsdpipe_dither_t dither = {0};
    dsdpipe_pcm_to_integers(&pcm, integers, 24, &dither);

    wav_file_t wav = read_wav("out/01.wav");
    assert_int_equal(wav.size, frames * frame_samples * 3);
    for (size_t i = 0; i < frames * frame_samples; i++) {
        assert_int_equal(get_le(wav.data + 3 * i, 3), (uint32_t)integers[i] & 0xFFFFFF);
    }
    free_wav(&wav);
    free(integers);
    dsdpcm_destroy(decoder);
    free(padded);
    free(dsd);
    free(expected);
}

static float largest_sample(const char *path)
{
    float largest = 0.0f;
    wav_file_t wav = read_wav(path);

    assert_int_equal(wav.bits, 32);
    for (size_t i = 0; i < wav.size / sizeof(float); i++) {
        float value;
        memcpy(&value, wav.data + i * sizeof(value), sizeof(value));
        largest = fabsf(value) > largest ? fabsf(value) : largest;
    }
    free_wav(&wav);
    return largest;
}

/** Without a setting the reference level of an SACD becomes that of a CD */
static void test_volume(void **state)
{
    static const dsdpipe_pcm_quality_t qualities[] = {
        DSDPIPE_PCM_QUALITY_NORMAL, DSDPIPE_PCM_QUALITY_HIGH
    };
    (void)state;

    for (int i = 0; i < 2; i++) {
        dsdpipe_track_result_t result;
        dsdpipe_t *pipe = open_noise(2, 2);
        assert_int_equal(dsdpipe_set_pcm_quality(pipe, qualities[i]), DSDPIPE_OK);
        assert_int_equal(dsdpipe_add_sink_wav(pipe, "out", 32, 0), DSDPIPE_OK);
        assert_int_equal(dsdpipe_run(pipe), DSDPIPE_OK);
        const float original = largest_sample("out/01.wav");
        assert_int_equal(dsdpipe_get_track_result(pipe, 1, &result), DSDPIPE_OK);
        assert_float_equal(result.peak, original, 1e-6);

        assert_int_equal(dsdpipe_set_pcm_volume(pipe, -12.0), DSDPIPE_OK);
        assert_int_equal(dsdpipe_run(pipe), DSDPIPE_OK);
        assert_float_equal(largest_sample("out/01.wav"), original * 0.251189, 1e-6);
        assert_int_equal(dsdpipe_get_track_result(pipe, 1, &result), DSDPIPE_OK);
        assert_float_equal(result.peak, original * 0.251189, 1e-6);
        dsdpipe_destroy(pipe);

        pipe = dsdpipe_create();
        dsdpipe_set_track_filename_format(pipe, DSDPIPE_TRACK_NUM_ONLY);
        assert_int_equal(dsdpipe_set_source_dsf(pipe, "in.dsf"), DSDPIPE_OK);
        assert_int_equal(dsdpipe_set_pcm_quality(pipe, qualities[i]), DSDPIPE_OK);
        assert_int_equal(dsdpipe_add_sink_wav(pipe, "out", 32, 0), DSDPIPE_OK);
        assert_int_equal(dsdpipe_run(pipe), DSDPIPE_OK);
        assert_float_equal(largest_sample("out/01.wav"), original * 1.995262, 1e-5);
        dsdpipe_destroy(pipe);
    }
}

static void test_volume_out_of_range(void **state)
{
    (void)state;
    dsdpipe_t *pipe = dsdpipe_create();
    assert_int_equal(dsdpipe_set_pcm_volume(pipe, DSDPIPE_PCM_MIN_VOLUME), DSDPIPE_OK);
    assert_int_equal(dsdpipe_set_pcm_volume(pipe, DSDPIPE_PCM_MAX_VOLUME), DSDPIPE_OK);
    assert_int_equal(dsdpipe_set_pcm_volume(pipe, DSDPIPE_PCM_MIN_VOLUME - 0.1),
                     DSDPIPE_ERROR_INVALID_ARG);
    assert_int_equal(dsdpipe_set_pcm_volume(pipe, DSDPIPE_PCM_MAX_VOLUME + 0.1),
                     DSDPIPE_ERROR_INVALID_ARG);
    assert_int_equal(dsdpipe_set_pcm_volume(pipe, NAN), DSDPIPE_ERROR_INVALID_ARG);
    dsdpipe_destroy(pipe);
}

/** The first track is above full scale, the second is silent */
static void test_tracks_that_are_too_loud(void **state)
{
    (void)state;
    const size_t frame_bytes = dsd_frame_bytes(DSD64_RATE, 2);
    const marker_t markers[] = {
        {MARK_TRACK_START, 0}, {MARK_TRACK_START, 6 * DSD64_RATE / FRAME_RATE}
    };
    dsdpipe_track_result_t loud, quiet;
    uint8_t *dsd = malloc(12 * frame_bytes);
    assert_non_null(dsd);
    memset(dsd, 0xDB, 4 * frame_bytes);                         /* three quarters ones */
    memset(dsd + 4 * frame_bytes, 0x69, 8 * frame_bytes);
    write_dff_audio("in.dff", DSD64_RATE, 2, false, dsd, 12, markers, 2);
    free(dsd);

    dsdpipe_t *pipe = dsdpipe_create();
    dsdpipe_set_track_filename_format(pipe, DSDPIPE_TRACK_NUM_ONLY);
    assert_int_equal(dsdpipe_set_source_dsdiff(pipe, "in.dff"), DSDPIPE_OK);
    assert_int_equal(dsdpipe_set_pcm_volume(pipe, 12.0), DSDPIPE_OK);
    assert_int_equal(dsdpipe_set_disc_log(pipe, "disc.log", "Test"), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_wav(pipe, "out", 16, 0), DSDPIPE_OK);
    assert_int_equal(dsdpipe_run(pipe), DSDPIPE_OK);
    assert_int_equal(dsdpipe_get_track_result(pipe, 1, &loud), DSDPIPE_OK);
    assert_int_equal(dsdpipe_get_track_result(pipe, 2, &quiet), DSDPIPE_OK);
    dsdpipe_destroy(pipe);

    /* The edges ring, so that the count is not exact */
    const uint64_t samples = 4 * PCM_RATE / FRAME_RATE * 2;
    assert_uint_in_range(loud.loud_samples, samples - 200, samples + 200);
    assert_true(loud.is_complete);
    assert_true(loud.peak > 1.5);
    assert_int_equal(quiet.loud_samples, 0);
    assert_true(quiet.peak < 0.01);

    size_t size;
    uint8_t *data = read_file("disc.log", &size);
    char *log = malloc(size + 1);
    assert_non_null(log);
    memcpy(log, data, size);
    log[size] = '\0';
    assert_non_null(strstr(log, "volume +12.0 dB\n"));
    assert_non_null(strstr(log, " samples too loud; peak +"));
    assert_non_null(strstr(log, "all tracks complete, 1 of 2 tracks too loud\n"));
    free(log);
    free(data);
}

static void check_wav_format(uint16_t channels, int bits, uint32_t mask)
{
    static const uint8_t guid_end[] = {
        0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71
    };
    const uint32_t type = bits == 32 ? 3 : 1;
    const uint32_t block = channels * (uint32_t)bits / 8;

    dsdpipe_t *pipe = open_noise(channels, 1);
    assert_int_equal(dsdpipe_add_sink_wav(pipe, "out", bits, 0), DSDPIPE_OK);
    assert_int_equal(dsdpipe_run(pipe), DSDPIPE_OK);
    dsdpipe_destroy(pipe);

    wav_file_t wav = read_wav("out/01.wav");
    const uint8_t *format = wav.file + 20;
    assert_int_equal(wav.size, PCM_RATE / FRAME_RATE * block);
    assert_memory_equal(wav.file + 12, "fmt ", 4);
    assert_int_equal(get_le(format + 2, 2), channels);
    assert_int_equal(get_le(format + 4, 4), PCM_RATE);
    assert_int_equal(get_le(format + 8, 4), PCM_RATE * block);
    assert_int_equal(get_le(format + 12, 2), block);
    assert_int_equal(get_le(format + 14, 2), bits);
    if (channels <= 2) {
        assert_int_equal(get_le(wav.file + 16, 4), 16);
        assert_int_equal(get_le(format, 2), type);
    } else {
        assert_int_equal(get_le(wav.file + 16, 4), 40);
        assert_int_equal(get_le(format, 2), 0xFFFE);
        assert_int_equal(get_le(format + 16, 2), 22);
        assert_int_equal(get_le(format + 18, 2), bits);
        assert_int_equal(get_le(format + 20, 4), mask);
        assert_int_equal(get_le(format + 24, 2), type);
        assert_memory_equal(format + 26, guid_end, sizeof(guid_end));
    }
    free_wav(&wav);
}

static void test_wav_names_the_speakers(void **state)
{
    (void)state;
    check_wav_format(2, 16, 0);
    check_wav_format(2, 32, 0);
    /* Front left, right and center, rear left and right; six channels have a subwoofer too */
    check_wav_format(5, 24, 0x37);
    check_wav_format(6, 24, 0x3F);
    check_wav_format(6, 32, 0x3F);
}

#define pcm_test(test) cmocka_unit_test_setup_teardown(test, enter_test_dir, leave_test_dir)

int main(void)
{
    const struct CMUnitTest tests[] = {
        pcm_test(test_24_bit_samples_are_rounded_and_limited),
        pcm_test(test_16_bit_samples_have_dither),
        pcm_test(test_every_bit_depth_has_the_same_level),
        pcm_test(test_high_quality_has_double_precision),
        pcm_test(test_volume),
        pcm_test(test_volume_out_of_range),
        pcm_test(test_tracks_that_are_too_loud),
        pcm_test(test_wav_names_the_speakers),
    };

    return cmocka_run_group_tests_name("PCM output", tests, NULL, NULL);
}
