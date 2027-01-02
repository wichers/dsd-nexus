/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Tests of the WavPack output, whose files are read with libwavpack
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

#include <libdsdpipe/dsdpipe.h>
#include <libdsdpipe/metadata_tags.h>
#include <libsautil/mem.h>

#include <wavpack.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <setjmp.h>
#include <cmocka.h>

static dsdpipe_t *create_pipe(int (*set_source)(dsdpipe_t *, const char *), const char *path)
{
    dsdpipe_t *pipe = dsdpipe_create();
    assert_non_null(pipe);
    dsdpipe_set_track_filename_format(pipe, DSDPIPE_TRACK_NUM_ONLY);
    assert_int_equal(set_source(pipe, path), DSDPIPE_OK);
    return pipe;
}

static void run_and_destroy(dsdpipe_t *pipe)
{
    if (dsdpipe_run(pipe) != DSDPIPE_OK) {
        fail_msg("dsdpipe_run: %s", dsdpipe_get_error_message(pipe));
    }
    dsdpipe_destroy(pipe);
}

static WavpackContext *open_wavpack(const char *path)
{
    char error[81] = "";
    WavpackContext *file = WavpackOpenFileInput(path, error, OPEN_TAGS | OPEN_DSD_NATIVE, 0);
    if (!file) {
        fail_msg("%s: %s", path, error);
    }
    return file;
}

/** All samples of a file, which has to know its length. Free with free(). */
static int32_t *read_samples(WavpackContext *file, size_t *count)
{
    const int64_t length = WavpackGetNumSamples64(file);
    const size_t channels = (size_t)WavpackGetNumChannels(file);
    assert_true(length > 0);

    /* One more than there should be */
    int32_t *samples = (int32_t *)calloc(((size_t)length + 1) * channels, sizeof(*samples));
    assert_non_null(samples);
    assert_int_equal(WavpackUnpackSamples(file, samples, (uint32_t)length + 1), length);
    assert_int_equal(WavpackGetNumErrors(file), 0);
    *count = (size_t)length * channels;
    return samples;
}

static void assert_wavpack_dsd(const char *path, uint32_t rate, uint16_t channels,
                               const uint8_t *dsd, size_t size)
{
    WavpackContext *file = open_wavpack(path);
    size_t count;

    assert_true(WavpackGetQualifyMode(file) & QMODE_DSD_MSB_FIRST);
    assert_int_equal(WavpackGetNativeSampleRate(file), rate);
    assert_int_equal(WavpackGetNumChannels(file), channels);
    int32_t *samples = read_samples(file, &count);
    assert_int_equal(count, size);
    for (size_t i = 0; i < size; i++) {
        if (samples[i] != dsd[i]) {
            fail_msg("%s: byte %zu is %d instead of %d", path, i, (int)samples[i], dsd[i]);
        }
    }
    free(samples);
    WavpackCloseFile(file);
}

/* =============================================================================
 * Audio
 * ===========================================================================*/

static void check_dsd(uint32_t rate, uint16_t channels, bool dst, uint32_t frames)
{
    static const dsdpipe_wavpack_audio_t modes[] = {DSDPIPE_WAVPACK_DSD, DSDPIPE_WAVPACK_DSD_FAST};
    const size_t size = frames * dsd_frame_bytes(rate, channels);
    uint8_t *dsd = make_noise(size, channels);

    write_dff_audio("in.dff", rate, channels, dst, dsd, frames, NULL, 0);
    for (size_t i = 0; i < sizeof(modes) / sizeof(modes[0]); i++) {
        dsdpipe_t *pipe = create_pipe(dsdpipe_set_source_dsdiff, "in.dff");
        assert_int_equal(dsdpipe_add_sink_wavpack(pipe, "out", modes[i]), DSDPIPE_OK);
        run_and_destroy(pipe);
        assert_wavpack_dsd("out/01.wv", rate, channels, dsd, size);
    }
    free(dsd);
}

static void test_dsd_is_the_same(void **state)
{
    (void)state;
    for (uint16_t channels = 1; channels <= 6; channels++) {
        check_dsd(DSD64_RATE, channels, false, 20);
    }
    check_dsd(4 * DSD64_RATE, 2, false, 3);
    check_dsd(3072000, 2, false, 3);
}

/** With more than one block for each of the threads of the encoder */
static void test_dst_source(void **state)
{
    (void)state;
    check_dsd(DSD64_RATE, 2, true, 400);
    check_dsd(DSD64_RATE, 6, true, 60);
}

static void test_tone_gets_smaller(void **state)
{
    (void)state;
    const uint32_t frames = 75;
    const size_t size = frames * dsd_frame_bytes(DSD64_RATE, 2);
    uint8_t *dsd = make_tone(frames, 2, 1000.0, 0.3);
    size_t high, fast;

    write_dsf("in.dsf", DSD64_RATE, 2, dsd, size, NULL, 0);
    dsdpipe_t *pipe = create_pipe(dsdpipe_set_source_dsf, "in.dsf");
    assert_int_equal(dsdpipe_add_sink_wavpack(pipe, "high", DSDPIPE_WAVPACK_DSD), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_wavpack(pipe, "fast", DSDPIPE_WAVPACK_DSD_FAST), DSDPIPE_OK);
    run_and_destroy(pipe);

    assert_wavpack_dsd("high/01.wv", DSD64_RATE, 2, dsd, size);
    assert_wavpack_dsd("fast/01.wv", DSD64_RATE, 2, dsd, size);
    free(read_file("high/01.wv", &high));
    free(read_file("fast/01.wv", &fast));
    assert_true(high < fast && fast < size);
    free(dsd);
}

static void test_tracks(void **state)
{
    (void)state;
    const uint32_t frame_samples = DSD64_RATE / FRAME_RATE;
    const size_t frame = dsd_frame_bytes(DSD64_RATE, 2);
    const marker_t markers[] = {
        {MARK_TRACK_START, 0}, {MARK_TRACK_START, 3 * frame_samples}
    };
    uint8_t *dsd = make_noise(8 * frame, 1);

    write_dff_audio("in.dff", DSD64_RATE, 2, false, dsd, 8, markers, 2);
    dsdpipe_t *pipe = create_pipe(dsdpipe_set_source_dsdiff, "in.dff");
    assert_int_equal(dsdpipe_add_sink_wavpack(pipe, "out", DSDPIPE_WAVPACK_DSD), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_dsf(pipe, "out", false), DSDPIPE_OK);
    run_and_destroy(pipe);

    assert_wavpack_dsd("out/01.wv", DSD64_RATE, 2, dsd, 3 * frame);
    assert_wavpack_dsd("out/02.wv", DSD64_RATE, 2, dsd + 3 * frame, 5 * frame);
    free(dsd);
}

/** WavPack has no files without audio, but the tracks around it are converted */
static void test_zero_length_track(void **state)
{
    (void)state;
    const uint32_t frame_samples = DSD64_RATE / FRAME_RATE;
    const size_t size = 2 * dsd_frame_bytes(DSD64_RATE, 2);
    const marker_t markers[] = {
        {MARK_TRACK_START, 0}, {MARK_TRACK_START, 2 * frame_samples}
    };
    uint8_t *dsd = make_noise(size, 1);

    write_dff_audio("in.dff", DSD64_RATE, 2, false, dsd, 2, markers, 2);
    dsdpipe_t *pipe = create_pipe(dsdpipe_set_source_dsdiff, "in.dff");
    assert_int_equal(dsdpipe_select_tracks_str(pipe, "2,1"), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_wavpack(pipe, "out", DSDPIPE_WAVPACK_DSD), DSDPIPE_OK);
    run_and_destroy(pipe);
    assert_wavpack_dsd("out/01.wv", DSD64_RATE, 2, dsd, size);
    free(dsd);
}

/** The same samples as in a WAV file, also those above full scale */
static void check_float(uint16_t channels, bool use_fp64)
{
    const uint32_t frames = 60;
    uint8_t *dsd = make_tone(frames, channels, 1000.0, 0.45);
    size_t count;

    write_dff_audio("in.dff", DSD64_RATE, channels, false, dsd, frames, NULL, 0);
    free(dsd);
    dsdpipe_t *pipe = create_pipe(dsdpipe_set_source_dsdiff, "in.dff");
    assert_int_equal(dsdpipe_set_pcm_use_fp64(pipe, use_fp64), DSDPIPE_OK);
    assert_int_equal(dsdpipe_set_pcm_volume(pipe, 12.0), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_wav(pipe, "out", 32, 0), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_wavpack(pipe, "out", DSDPIPE_WAVPACK_FLOAT), DSDPIPE_OK);
    run_and_destroy(pipe);

    wav_file_t wav = read_wav("out/01.wav");
    WavpackContext *file = open_wavpack("out/01.wv");
    assert_true(WavpackGetMode(file) & MODE_FLOAT);
    assert_true(WavpackGetMode(file) & MODE_LOSSLESS);
    assert_int_equal(WavpackGetFloatNormExp(file), 127);
    assert_int_equal(WavpackGetNativeSampleRate(file), wav.sample_rate);
    assert_int_equal(WavpackGetNumChannels(file), channels);

    int32_t *samples = read_samples(file, &count);
    bool is_above_full_scale = false;
    assert_int_equal(count * 4, wav.size);
    for (size_t i = 0; i < count; i++) {
        const uint8_t *bytes = wav.data + 4 * i;
        const uint32_t expected = bytes[0] | bytes[1] << 8 | bytes[2] << 16 |
                                  (uint32_t)bytes[3] << 24;
        float value;
        assert_int_equal((uint32_t)samples[i], expected);
        memcpy(&value, &expected, sizeof(value));
        is_above_full_scale |= value > 1.0f;
    }
    assert_true(is_above_full_scale);
    free(samples);
    WavpackCloseFile(file);
    free_wav(&wav);
}

static void test_float_is_the_same_as_wav(void **state)
{
    (void)state;
    check_float(2, false);
    check_float(2, true);
    check_float(6, false);
}

static void test_unknown_audio_is_refused(void **state)
{
    (void)state;
    dsdpipe_t *pipe = dsdpipe_create();
    assert_int_equal(dsdpipe_add_sink_wavpack(pipe, "out", (dsdpipe_wavpack_audio_t)3),
                     DSDPIPE_ERROR_INVALID_ARG);
    dsdpipe_destroy(pipe);
}

/* =============================================================================
 * Tags
 * ===========================================================================*/

static const uint8_t s_jpeg[] = "\xFF\xD8\xFF\xE0 picture with a zero \0 in it";

static void write_tagged_source(void)
{
    const size_t size = 2 * dsd_frame_bytes(DSD64_RATE, 2);
    uint8_t *dsd = make_noise(size, 5);
    dsdpipe_metadata_t metadata;
    uint8_t *tag;
    size_t tag_size;

    dsdpipe_metadata_init(&metadata);
    metadata.album_title = sa_strdup("Album");
    metadata.album_artist = sa_strdup("Band");
    metadata.track_title = sa_strdup("Caf\xC3\xA9");
    metadata.track_performer = sa_strdup("Singer");
    metadata.year = 1999;
    metadata.track_total = 9;
    metadata.disc_number = 1;
    metadata.disc_total = 2;
    metadata.tags = metadata_tags_create();
    metadata_tags_set(metadata.tags, "TXXX:Mood", "Blue");
    metadata_tags_set(metadata.tags, "TXXX:Year", "Not the year");
    metadata_tags_set(metadata.tags, "TXXX:B\xC3\xA4" "d", "Odd name");
    metadata_tags_set(metadata.tags, "TXXX:REPLAYGAIN_TRACK_GAIN", "+1.23 dB");
    assert_int_equal(dsdpipe_metadata_set_picture(&metadata, "image/jpeg", s_jpeg, sizeof(s_jpeg)),
                     DSDPIPE_OK);
    assert_int_equal(dsdpipe_id3_render(&metadata, 3, &tag, &tag_size), DSDPIPE_OK);
    write_dsf("in.dsf", DSD64_RATE, 2, dsd, size, tag, tag_size);
    free(tag);
    free(dsd);
    dsdpipe_metadata_free(&metadata);
}

static void assert_tag(WavpackContext *file, const char *name, const char *expected)
{
    char value[64] = "";
    WavpackGetTagItem(file, name, value, sizeof(value));
    assert_string_equal(value, expected);
}

static void test_tags(void **state)
{
    (void)state;
    write_tagged_source();
    dsdpipe_t *pipe = create_pipe(dsdpipe_set_source_dsf, "in.dsf");
    assert_int_equal(dsdpipe_add_sink_wavpack(pipe, "dsd", DSDPIPE_WAVPACK_DSD), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_wavpack(pipe, "float", DSDPIPE_WAVPACK_FLOAT), DSDPIPE_OK);
    run_and_destroy(pipe);

    static const char *const paths[] = {"dsd/03.wv", "float/03.wv"};
    for (size_t i = 0; i < 2; i++) {
        WavpackContext *file = open_wavpack(paths[i]);
        assert_tag(file, "Album", "Album");
        assert_tag(file, "Album Artist", "Band");
        assert_tag(file, "Title", "Caf\xC3\xA9");
        assert_tag(file, "Artist", "Singer");
        assert_tag(file, "Year", "1999");
        assert_tag(file, "Track", "3/9");
        assert_tag(file, "Disc", "1/2");
        assert_tag(file, "Mood", "Blue");
        assert_tag(file, "B\xC3\xA4" "d", "");
        /* The conversion to PCM changes the volume */
        assert_tag(file, "REPLAYGAIN_TRACK_GAIN", i == 0 ? "+1.23 dB" : "");

        char cover[128];
        static const char name[] = "cover.jpg";
        assert_int_equal(WavpackGetBinaryTagItem(file, "Cover Art (Front)", cover, sizeof(cover)),
                         sizeof(name) + sizeof(s_jpeg));
        assert_memory_equal(cover, name, sizeof(name));
        assert_memory_equal(cover + sizeof(name), s_jpeg, sizeof(s_jpeg));
        WavpackCloseFile(file);
    }
}

#define file_test(name) cmocka_unit_test_setup_teardown(name, enter_test_dir, leave_test_dir)

int main(void)
{
    const struct CMUnitTest tests[] = {
        file_test(test_dsd_is_the_same),
        file_test(test_dst_source),
        file_test(test_tone_gets_smaller),
        file_test(test_tracks),
        file_test(test_zero_length_track),
        file_test(test_float_is_the_same_as_wav),
        file_test(test_unknown_audio_is_refused),
        file_test(test_tags),
    };
    return cmocka_run_group_tests(tests, NULL, NULL);
}
