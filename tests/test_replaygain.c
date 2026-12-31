/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Loudness of tracks, and the ReplayGain values of FLAC files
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
#include "loudness.h"

#include <libdsdpipe/dsdpipe.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <setjmp.h>
#include <cmocka.h>

/* =============================================================================
 * Meter, with the signals of EBU Tech 3341
 * ===========================================================================*/

static dsdpipe_loudness_t *create_meter(uint32_t sample_rate, uint16_t channels)
{
    const dsdpipe_format_t format = {
        .type = DSDPIPE_FORMAT_PCM_FLOAT32, .sample_rate = sample_rate,
        .channel_count = channels, .bits_per_sample = 32,
    };
    dsdpipe_loudness_t *meter = dsdpipe_loudness_create(&format);
    assert_non_null(meter);
    dsdpipe_loudness_start_track(meter);
    return meter;
}

/**
 * @param levels Peak of each channel in dB
 * @param piece Samples per call, so that calls do not end with the blocks of the meter
 */
static void add_sine(dsdpipe_loudness_t *meter, uint32_t sample_rate, uint16_t channels,
                     double frequency, const double *levels, double seconds, bool is_double)
{
    const size_t samples = (size_t)(seconds * sample_rate);
    const size_t piece = 1177;
    float *floats = malloc(piece * channels * sizeof(*floats));
    double *doubles = malloc(piece * channels * sizeof(*doubles));
    assert_non_null(floats);
    assert_non_null(doubles);

    for (size_t done = 0; done < samples; done += piece) {
        const size_t count = samples - done < piece ? samples - done : piece;
        for (size_t i = 0; i < count; i++) {
            const double sine = sin(2.0 * 3.14159265358979323846 * frequency *
                                    (double)(done + i) / sample_rate);
            for (uint16_t c = 0; c < channels; c++) {
                doubles[i * channels + c] = sine * pow(10.0, levels[c] / 20.0);
                floats[i * channels + c] = (float)doubles[i * channels + c];
            }
        }
        const dsdpipe_buffer_t pcm = {
            .data = is_double ? (uint8_t *)doubles : (uint8_t *)floats,
            .size = count * channels * (is_double ? sizeof(double) : sizeof(float)),
            .format = {
                .type = is_double ? DSDPIPE_FORMAT_PCM_FLOAT64 : DSDPIPE_FORMAT_PCM_FLOAT32,
                .bits_per_sample = is_double ? 64 : 32,
            },
        };
        assert_int_equal(dsdpipe_loudness_add(meter, &pcm), DSDPIPE_OK);
    }
    free(floats);
    free(doubles);
}

static void test_loudness_at_every_rate(void **state)
{
    static const uint32_t rates[] = {44100, 48000, 88200, 96000, 176400, 192000, 352800};
    static const double levels[] = {-23.0, -23.0};
    (void)state;

    for (size_t i = 0; i < sizeof(rates) / sizeof(rates[0]); i++) {
        for (int is_double = 0; is_double < 2; is_double++) {
            dsdpipe_loudness_t *meter = create_meter(rates[i], 2);
            add_sine(meter, rates[i], 2, 1000.0, levels, 3.0, is_double);
            assert_float_equal(dsdpipe_loudness_of_track(meter), -23.0, 0.05);
            dsdpipe_loudness_destroy(meter);
        }
    }
}

static void test_quiet_parts_do_not_count(void **state)
{
    static const double loud[] = {-23.0, -23.0};
    static const double quiet[] = {-36.0, -36.0};
    static const double silent[] = {-72.0, -72.0};
    (void)state;

    dsdpipe_loudness_t *meter = create_meter(48000, 2);
    add_sine(meter, 48000, 2, 1000.0, silent, 10.0, false);
    add_sine(meter, 48000, 2, 1000.0, quiet, 10.0, false);
    add_sine(meter, 48000, 2, 1000.0, loud, 60.0, false);
    add_sine(meter, 48000, 2, 1000.0, quiet, 10.0, false);
    add_sine(meter, 48000, 2, 1000.0, silent, 10.0, false);
    assert_float_equal(dsdpipe_loudness_of_track(meter), -23.0, 0.1);
    dsdpipe_loudness_destroy(meter);
}

static void test_multichannel_loudness(void **state)
{
    /* Front left and right, center, rear left and right */
    static const double five[] = {-28.0, -28.0, -24.0, -30.0, -30.0};
    /* The subwoofer channel does not count */
    static const double six[] = {-28.0, -28.0, -24.0, 0.0, -30.0, -30.0};
    (void)state;

    dsdpipe_loudness_t *meter = create_meter(88200, 5);
    add_sine(meter, 88200, 5, 1000.0, five, 5.0, false);
    assert_float_equal(dsdpipe_loudness_of_track(meter), -23.0, 0.1);
    dsdpipe_loudness_destroy(meter);

    meter = create_meter(88200, 6);
    add_sine(meter, 88200, 6, 1000.0, six, 5.0, false);
    assert_float_equal(dsdpipe_loudness_of_track(meter), -23.0, 0.1);
    dsdpipe_loudness_destroy(meter);
}

static void test_ultrasonic_noise_does_not_count(void **state)
{
    static const double levels[] = {-20.0, -20.0};
    (void)state;

    dsdpipe_loudness_t *meter = create_meter(352800, 2);
    add_sine(meter, 352800, 2, 80000.0, levels, 2.0, false);
    assert_true(dsdpipe_loudness_of_track(meter) < -50.0);
    dsdpipe_loudness_destroy(meter);
}

static void test_tracks_and_album(void **state)
{
    static const double loud[] = {-10.0, -10.0};
    static const double softer[] = {-16.0, -16.0};
    (void)state;

    dsdpipe_loudness_t *meter = create_meter(48000, 2);
    assert_true(isinf(dsdpipe_loudness_of_track(meter)));
    add_sine(meter, 48000, 2, 1000.0, loud, 10.0, false);
    assert_float_equal(dsdpipe_loudness_of_track(meter), -10.0, 0.05);
    dsdpipe_loudness_start_track(meter);
    add_sine(meter, 48000, 2, 1000.0, softer, 10.0, false);
    assert_float_equal(dsdpipe_loudness_of_track(meter), -16.0, 0.05);
    /* Average of the power */
    assert_float_equal(dsdpipe_loudness_of_album(meter), -12.04, 0.05);
    dsdpipe_loudness_destroy(meter);
}

/* =============================================================================
 * FLAC files
 * ===========================================================================*/

#define TRACK_FRAMES 75u

/** Two tracks, the second half as loud; without markers it is one */
static dsdpipe_t *open_tones(bool has_markers)
{
    const size_t size = TRACK_FRAMES * dsd_frame_bytes(DSD64_RATE, 2);
    const marker_t markers[] = {
        {MARK_TRACK_START, 0}, {MARK_TRACK_START, TRACK_FRAMES * (DSD64_RATE / FRAME_RATE)}
    };
    uint8_t *dsd = malloc(2 * size);
    uint8_t *loud = make_tone(TRACK_FRAMES, 2, 1000.0, 0.4);
    uint8_t *softer = make_tone(TRACK_FRAMES, 2, 1000.0, 0.2);
    assert_non_null(dsd);
    memcpy(dsd, loud, size);
    memcpy(dsd + size, softer, size);
    write_dff_audio("in.dff", DSD64_RATE, 2, false, dsd, 2 * TRACK_FRAMES, markers,
                    has_markers ? 2 : 0);
    free(dsd);
    free(loud);
    free(softer);

    dsdpipe_t *pipe = dsdpipe_create();
    dsdpipe_set_track_filename_format(pipe, DSDPIPE_TRACK_NUM_ONLY);
    assert_int_equal(dsdpipe_set_source_dsdiff(pipe, "in.dff"), DSDPIPE_OK);
    assert_int_equal(dsdpipe_set_replaygain(pipe, true), DSDPIPE_OK);
    return pipe;
}

/** Text of a comment, or NULL. Free with free(). */
static char *read_comment(const char *path, const char *name)
{
    size_t size = 0;
    uint8_t *flac = read_file(path, &size);
    const size_t name_size = strlen(name);
    char *text = NULL;

    for (size_t i = 4; !text && i + 4 + name_size < size; i++) {
        const size_t length = flac[i - 4] | flac[i - 3] << 8;
        if (memcmp(flac + i, name, name_size) == 0 && flac[i + name_size] == '=' &&
            length > name_size && i + length <= size) {
            text = calloc(1, length - name_size);
            assert_non_null(text);
            memcpy(text, flac + i + name_size + 1, length - name_size - 1);
        }
    }
    free(flac);
    return text;
}

static void assert_comment(const char *path, const char *name, double expected, double tolerance)
{
    char *text = read_comment(path, name);
    assert_non_null(text);
    assert_float_equal(strtod(text, NULL), expected, tolerance);
    free(text);
}

static void assert_no_comment(const char *path, const char *name)
{
    char *text = read_comment(path, name);
    assert_null(text);
}

/** A block of audio starts behind the last block of metadata; every block has to be whole */
static size_t metadata_end(const uint8_t *flac, size_t size)
{
    size_t position = 4;
    bool is_last = false;

    assert_memory_equal(flac, "fLaC", 4);
    while (!is_last) {
        assert_true(position + 4 < size);
        is_last = flac[position] & 0x80;
        position += 4 + ((size_t)flac[position + 1] << 16 | (size_t)flac[position + 2] << 8 |
                         flac[position + 3]);
    }
    assert_true(position + 2 < size);
    assert_int_equal(flac[position], 0xFF);
    assert_int_equal(flac[position + 1] & 0xFC, 0xF8);
    return position;
}

static void test_values_of_an_album(void **state)
{
    (void)state;
    if (!dsdpipe_has_flac_support()) {
        skip();
    }

    dsdpipe_t *pipe = open_tones(true);
    write_file("cover.jpg", (const uint8_t *)"\xFF\xD8\xFF\xE0 cover", 10);
    assert_int_equal(dsdpipe_add_sink_flac(pipe, "out", 24, 0), DSDPIPE_OK);
    assert_int_equal(dsdpipe_run(pipe), DSDPIPE_OK);

    /* Stereo at 1 kHz: the loudness is the peak in dB, here 6 dB louder than the source */
    const double first = -18.0 - (20.0 * log10(0.4) + 6.0);
    const double second = first + 6.02;
    assert_comment("out/01.flac", "REPLAYGAIN_TRACK_GAIN", first, 0.1);
    assert_comment("out/01.flac", "REPLAYGAIN_TRACK_PEAK", 0.798, 0.01);
    assert_comment("out/02.flac", "REPLAYGAIN_TRACK_GAIN", second, 0.1);
    assert_comment("out/02.flac", "REPLAYGAIN_TRACK_PEAK", 0.399, 0.01);
    for (int i = 1; i <= 2; i++) {
        const char *path = i == 1 ? "out/01.flac" : "out/02.flac";
        assert_comment(path, "REPLAYGAIN_ALBUM_GAIN", first + 2.04, 0.1);
        assert_comment(path, "REPLAYGAIN_ALBUM_PEAK", 0.798, 0.01);
    }
    char *text = read_comment("out/01.flac", "REPLAYGAIN_TRACK_GAIN");
    assert_string_equal(text + strlen(text) - 3, " dB");
    assert_true(text[0] == '-');
    free(text);

    /* The audio is that of a file without the values */
    size_t size = 0, plain_size = 0;
    uint8_t *flac = read_file("out/01.flac", &size);
    assert_int_equal(dsdpipe_set_replaygain(pipe, false), DSDPIPE_OK);
    assert_int_equal(dsdpipe_run(pipe), DSDPIPE_OK);
    dsdpipe_destroy(pipe);
    assert_no_comment("out/01.flac", "REPLAYGAIN_TRACK_GAIN");
    uint8_t *plain = read_file("out/01.flac", &plain_size);
    const size_t start = metadata_end(flac, size);
    const size_t plain_start = metadata_end(plain, plain_size);
    assert_int_equal(size - start, plain_size - plain_start);
    assert_memory_equal(flac + start, plain + plain_start, size - start);
    free(flac);
    free(plain);
}

/** The volume of the file counts, and what is cut off is not in it */
static void test_values_follow_the_volume(void **state)
{
    (void)state;
    if (!dsdpipe_has_flac_support()) {
        skip();
    }

    dsdpipe_t *pipe = open_tones(true);
    assert_int_equal(dsdpipe_set_pcm_volume(pipe, 0.0), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_flac(pipe, "out", 24, 0), DSDPIPE_OK);
    assert_int_equal(dsdpipe_run(pipe), DSDPIPE_OK);
    assert_comment("out/01.flac", "REPLAYGAIN_TRACK_GAIN", -18.0 - 20.0 * log10(0.4), 0.1);
    assert_int_equal(dsdpipe_set_pcm_volume(pipe, 12.0), DSDPIPE_OK);
    assert_int_equal(dsdpipe_run(pipe), DSDPIPE_OK);
    dsdpipe_destroy(pipe);
    assert_comment("out/01.flac", "REPLAYGAIN_TRACK_PEAK", 1.0, 0.0);
}

/** Some tracks are no album, and one track can be a part of one */
static void test_no_album_values(void **state)
{
    (void)state;
    if (!dsdpipe_has_flac_support()) {
        skip();
    }

    for (int i = 0; i < 2; i++) {
        dsdpipe_t *pipe = open_tones(i == 0);
        assert_int_equal(dsdpipe_select_tracks_str(pipe, "1"), DSDPIPE_OK);
        assert_int_equal(dsdpipe_add_sink_flac(pipe, "out", 16, 0), DSDPIPE_OK);
        assert_int_equal(dsdpipe_run(pipe), DSDPIPE_OK);
        dsdpipe_destroy(pipe);
        char *text = read_comment("out/01.flac", "REPLAYGAIN_TRACK_GAIN");
        assert_non_null(text);
        free(text);
        assert_no_comment("out/01.flac", "REPLAYGAIN_ALBUM_GAIN");
    }
}

static void test_silent_track_has_no_values(void **state)
{
    (void)state;
    if (!dsdpipe_has_flac_support()) {
        skip();
    }

    const size_t size = TRACK_FRAMES * dsd_frame_bytes(DSD64_RATE, 2);
    uint8_t *dsd = malloc(size);
    assert_non_null(dsd);
    memset(dsd, 0x69, size);
    write_dsf("in.dsf", DSD64_RATE, 2, dsd, size, NULL, 0);
    free(dsd);

    dsdpipe_t *pipe = dsdpipe_create();
    dsdpipe_set_track_filename_format(pipe, DSDPIPE_TRACK_NUM_ONLY);
    assert_int_equal(dsdpipe_set_source_dsf(pipe, "in.dsf"), DSDPIPE_OK);
    assert_int_equal(dsdpipe_set_replaygain(pipe, true), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_flac(pipe, "out", 24, 0), DSDPIPE_OK);
    assert_int_equal(dsdpipe_run(pipe), DSDPIPE_OK);
    dsdpipe_destroy(pipe);
    assert_no_comment("out/01.flac", "REPLAYGAIN_TRACK_GAIN");
}

#define file_test(test) cmocka_unit_test_setup_teardown(test, enter_test_dir, leave_test_dir)

int main(void)
{
    const struct CMUnitTest tests[] = {
        cmocka_unit_test(test_loudness_at_every_rate),
        cmocka_unit_test(test_quiet_parts_do_not_count),
        cmocka_unit_test(test_multichannel_loudness),
        cmocka_unit_test(test_ultrasonic_noise_does_not_count),
        cmocka_unit_test(test_tracks_and_album),
        file_test(test_values_of_an_album),
        file_test(test_values_follow_the_volume),
        file_test(test_no_album_values),
        file_test(test_silent_track_has_no_values),
    };

    return cmocka_run_group_tests_name("ReplayGain", tests, NULL, NULL);
}
