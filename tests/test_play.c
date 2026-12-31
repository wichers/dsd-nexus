/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Playback of libdsdpipe: the same samples as a conversion, from any position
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
#include "iso_builder.h"

#include <libdsdpipe/dsdpipe.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <setjmp.h>
#include <cmocka.h>

#define FRAME_SAMPLES (DSD64_RATE / FRAME_RATE)
#define PCM_FRAME_BYTES (DSD64_RATE / 32 / FRAME_RATE * 2 * sizeof(float))

static void open_source(dsdpipe_t *pipe, const char *path)
{
    const char *extension = strrchr(path, '.');
    int result;

    if (strcmp(extension, ".dsf") == 0) {
        result = dsdpipe_set_source_dsf(pipe, path);
    } else if (strcmp(extension, ".dff") == 0) {
        result = dsdpipe_set_source_dsdiff(pipe, path);
    } else {
        result = dsdpipe_set_source_sacd(pipe, path, DSDPIPE_CHANNEL_STEREO);
    }
    if (result != DSDPIPE_OK) {
        fail_msg("%s: %s", path, dsdpipe_get_error_message(pipe));
    }
}

static dsdpipe_t *start_playback(const char *path)
{
    dsdpipe_t *pipe = dsdpipe_create();
    dsdpipe_format_t format;
    assert_non_null(pipe);
    open_source(pipe, path);
    assert_int_equal(dsdpipe_set_keep_pauses(pipe, true), DSDPIPE_OK);
    assert_int_equal(dsdpipe_play_start(pipe, &format), DSDPIPE_OK);
    assert_int_equal(format.type, DSDPIPE_FORMAT_PCM_FLOAT32);
    assert_int_equal(format.sample_rate, DSD64_RATE / 32);
    assert_int_equal(format.channel_count, 2);
    return pipe;
}

/** Read to the end of the track and compare with the end of a WAV file */
static void assert_plays(dsdpipe_t *pipe, uint8_t track, uint32_t frame, const wav_file_t *wav)
{
    size_t position = frame * PCM_FRAME_BYTES;
    const void *samples;
    size_t size;

    assert_int_equal(dsdpipe_play_seek(pipe, track, frame), DSDPIPE_OK);
    for (;;) {
        assert_int_equal(dsdpipe_play_read(pipe, &samples, &size), DSDPIPE_OK);
        if (size == 0) {
            break;
        }
        assert_true(size <= wav->size - position);
        assert_memory_equal(samples, wav->data + position, size);
        position += size;
    }
    assert_int_equal(position, wav->size);
}

/** Every track, from several positions and in an order that goes back */
static void check_playback(const char *path, uint8_t tracks)
{
    dsdpipe_t *pipe = dsdpipe_create();
    assert_non_null(pipe);
    open_source(pipe, path);
    dsdpipe_set_keep_pauses(pipe, true);
    dsdpipe_set_track_filename_format(pipe, DSDPIPE_TRACK_NUM_ONLY);
    assert_int_equal(dsdpipe_add_sink_wav(pipe, "out", 32, 0), DSDPIPE_OK);
    assert_int_equal(dsdpipe_run(pipe), DSDPIPE_OK);
    dsdpipe_destroy(pipe);

    pipe = start_playback(path);
    for (uint8_t track = tracks; track > 0; track--) {
        char name[32];
        snprintf(name, sizeof(name), "out/%02d.wav", track);
        wav_file_t wav = read_wav(name);
        const uint32_t frames = (uint32_t)((wav.size + PCM_FRAME_BYTES - 1) / PCM_FRAME_BYTES);
        const uint32_t positions[] = {0, frames - 1, 1, frames / 2, 0};

        for (size_t i = 0; i < sizeof(positions) / sizeof(positions[0]); i++) {
            assert_plays(pipe, track, positions[i], &wav);
        }
        assert_int_equal(dsdpipe_play_seek(pipe, track, frames), DSDPIPE_ERROR_INVALID_ARG);
        free_wav(&wav);
    }
    dsdpipe_destroy(pipe);
}

static void test_dsf(void **state)
{
    (void)state;
    const size_t size = 40 * dsd_frame_bytes(DSD64_RATE, 2) + 2002;
    uint8_t *dsd = make_noise(size, 1);
    write_dsf("in.dsf", DSD64_RATE, 2, dsd, size, NULL, 0);
    free(dsd);
    check_playback("in.dsf", 1);
}

static void test_dsdiff(void **state)
{
    (void)state;
    uint8_t *dsd = make_noise(60 * dsd_frame_bytes(DSD64_RATE, 2), 2);

    for (int dst = 0; dst <= 1; dst++) {
        /* Only DSD can be split inside a frame. The second track has a pause behind it. */
        const uint32_t split = 32 * FRAME_SAMPLES + (dst ? 0 : 800);
        const marker_t markers[] = {
            {MARK_TRACK_START, 0}, {MARK_TRACK_START, split},
            {MARK_TRACK_STOP, 50 * FRAME_SAMPLES}, {MARK_TRACK_START, 53 * FRAME_SAMPLES}
        };
        write_dff_audio("in.dff", DSD64_RATE, 2, dst, dsd, 60, markers, 4);
        check_playback("in.dff", 3);
    }
    free(dsd);
}

static void write_iso(const char *path)
{
    iso_disc_t disc;
    iso_image_t image;
    iso_default_disc(&disc, FRAME_FORMAT_DSD_3_IN_14);
    iso_build(&disc, &image);
    assert_true(iso_write(&image, path, 0, 0));
    iso_free(&image);
}

static void test_sacd(void **state)
{
    (void)state;
    write_iso("in.iso");
    check_playback("in.iso", 2);
}

static void test_damaged_frames_are_silent(void **state)
{
    (void)state;
    uint8_t *dsd = make_noise(dsd_frame_bytes(DSD64_RATE, 2), 3);
    uint8_t *good = malloc(dsd_frame_bytes(DSD64_RATE, 2) + 1);
    static const uint8_t bad[] = {0x80};
    const uint8_t *frames[40];
    uint32_t sizes[40];
    assert_non_null(good);
    good[0] = 0;
    memcpy(good + 1, dsd, dsd_frame_bytes(DSD64_RATE, 2));
    for (size_t i = 0; i < 40; i++) {
        const bool is_bad = i >= 20;
        frames[i] = is_bad ? bad : good;
        sizes[i] = is_bad ? sizeof(bad) : (uint32_t)dsd_frame_bytes(DSD64_RATE, 2) + 1;
    }
    const dff_spec_t spec = {
        .sample_rate = DSD64_RATE, .channels = 2, .dst = true,
        .frames = frames, .frame_sizes = sizes, .frame_count = 40
    };
    write_dff("in.dff", &spec);
    free(dsd);
    free(good);

    dsdpipe_t *pipe = start_playback("in.dff");
    const void *samples;
    size_t size;
    size_t total = 0;
    assert_int_equal(dsdpipe_play_seek(pipe, 1, 0), DSDPIPE_OK);
    do {
        assert_int_equal(dsdpipe_play_read(pipe, &samples, &size), DSDPIPE_OK);
        total += size;
    } while (size > 0);
    assert_int_equal(total, 40 * PCM_FRAME_BYTES);

    /* From here on there is nothing else */
    int result;
    assert_int_equal(dsdpipe_play_seek(pipe, 1, 25), DSDPIPE_OK);
    do {
        result = dsdpipe_play_read(pipe, &samples, &size);
    } while (result == DSDPIPE_OK && size > 0);
    assert_int_equal(result, DSDPIPE_ERROR_DST_DECODE);
    dsdpipe_destroy(pipe);
}

static void test_calls_in_the_wrong_state(void **state)
{
    (void)state;
    dsdpipe_format_t format;
    const void *samples;
    size_t size;
    write_iso("in.iso");

    dsdpipe_t *pipe = dsdpipe_create();
    assert_int_equal(dsdpipe_play_start(pipe, &format), DSDPIPE_ERROR_NO_SOURCE);
    open_source(pipe, "in.iso");
    assert_int_equal(dsdpipe_play_seek(pipe, 1, 0), DSDPIPE_ERROR_INVALID_STATE);
    assert_int_equal(dsdpipe_add_sink_wav(pipe, "out", 32, 0), DSDPIPE_OK);
    assert_int_equal(dsdpipe_play_start(pipe, &format), DSDPIPE_ERROR_INVALID_STATE);
    assert_int_equal(dsdpipe_clear_sinks(pipe), DSDPIPE_OK);

    /* A rate that is refused leaves the pipeline ready for another one */
    assert_int_equal(dsdpipe_set_pcm_sample_rate(pipe, 50000), DSDPIPE_OK);
    assert_int_equal(dsdpipe_play_start(pipe, &format), DSDPIPE_ERROR_UNSUPPORTED);
    assert_int_equal(dsdpipe_set_pcm_sample_rate(pipe, 48000), DSDPIPE_OK);
    assert_int_equal(dsdpipe_play_start(pipe, &format), DSDPIPE_OK);
    assert_int_equal(format.sample_rate, 48000);

    assert_int_equal(dsdpipe_play_read(pipe, &samples, &size), DSDPIPE_ERROR_INVALID_STATE);
    assert_int_equal(dsdpipe_play_seek(pipe, 3, 0), DSDPIPE_ERROR_TRACK_NOT_FOUND);
    assert_int_equal(dsdpipe_play_read(pipe, &samples, &size), DSDPIPE_ERROR_INVALID_STATE);
    assert_int_equal(dsdpipe_run(pipe), DSDPIPE_ERROR_ALREADY_RUNNING);
    assert_int_equal(dsdpipe_set_source_dsf(pipe, "in.dsf"), DSDPIPE_ERROR_ALREADY_RUNNING);
    assert_int_equal(dsdpipe_play_seek(pipe, 1, 0), DSDPIPE_OK);
    dsdpipe_cancel(pipe);
    assert_int_equal(dsdpipe_play_read(pipe, &samples, &size), DSDPIPE_ERROR_CANCELLED);

    /* The pipeline can be used for a conversion afterwards */
    dsdpipe_play_stop(pipe);
    dsdpipe_play_stop(pipe);
    assert_int_equal(dsdpipe_reset(pipe), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_dsf(pipe, "out", false), DSDPIPE_OK);
    assert_int_equal(dsdpipe_run(pipe), DSDPIPE_OK);
    dsdpipe_destroy(pipe);
}

#define play_test(name) cmocka_unit_test_setup_teardown(name, enter_test_dir, leave_test_dir)

int main(void)
{
    const struct CMUnitTest tests[] = {
        play_test(test_dsf),
        play_test(test_dsdiff),
        play_test(test_sacd),
        play_test(test_damaged_frames_are_silent),
        play_test(test_calls_in_the_wrong_state),
    };

    return cmocka_run_group_tests_name("dsdpipe playback", tests, NULL, NULL);
}
