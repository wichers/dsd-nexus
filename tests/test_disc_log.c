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
 * @file test_disc_log.c
 * @brief The results of the tracks and the disc log written from them
 */

#include "dsdpipe_fixtures.h"
#include "iso_builder.h"

#include <libdsdpipe/dsdpipe.h>
#include <libsautil/sa_path.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <setjmp.h>
#include <cmocka.h>

#define PROGRAM "Test program 1.2"
#define TRACK_FRAMES 90
#define ALL_FRAMES (2 * TRACK_FRAMES)

/** What is wrong with a frame of the source */
typedef enum { FRAME_GOOD, FRAME_EMPTY, FRAME_DAMAGED } frame_state_t;

/** Two tracks of DST frames in a folder of their own */
static void write_source(frame_state_t (*get_state)(uint32_t frame))
{
    /* A compressed frame that ends in its header */
    static const uint8_t damaged[] = {0xFF, 0xFF, 0xFF, 0xFF};
    const size_t frame_bytes = dsd_frame_bytes(DSD64_RATE, 2);
    const uint32_t frame_samples = DSD64_RATE / FRAME_RATE;
    const marker_t markers[] = {
        {MARK_TRACK_START, 0}, {MARK_TRACK_START, TRACK_FRAMES * frame_samples}
    };
    uint8_t *stored = make_noise(frame_bytes + 1, 5);
    const uint8_t *frames[ALL_FRAMES];
    uint32_t sizes[ALL_FRAMES];

    stored[0] = 0;
    for (uint32_t i = 0; i < ALL_FRAMES; i++) {
        const frame_state_t state = get_state(i);
        frames[i] = state == FRAME_DAMAGED ? damaged : stored;
        sizes[i] = state == FRAME_GOOD ? (uint32_t)frame_bytes + 1
                   : state == FRAME_DAMAGED ? (uint32_t)sizeof(damaged) : 0;
    }
    const dff_spec_t spec = {
        .sample_rate = DSD64_RATE, .channels = 2, .dst = true,
        .frames = frames, .frame_sizes = sizes, .frame_count = ALL_FRAMES,
        .markers = markers, .marker_count = 2
    };
    assert_int_equal(sa_mkdir_p("private", NULL, 0755), 0);
    write_dff("private/album.dff", &spec);
    free(stored);
}

static dsdpipe_t *open_source(const char *log_path)
{
    dsdpipe_t *pipe = dsdpipe_create();
    assert_non_null(pipe);
    dsdpipe_set_track_filename_format(pipe, DSDPIPE_TRACK_NUM_ONLY);
    assert_int_equal(dsdpipe_set_source_dsdiff(pipe, "private/album.dff"), DSDPIPE_OK);
    assert_int_equal(dsdpipe_set_disc_log(pipe, log_path, PROGRAM), DSDPIPE_OK);
    return pipe;
}

static char *read_log(const char *path)
{
    size_t size;
    uint8_t *data = read_file(path, &size);
    char *text = malloc(size + 1);

    assert_non_null(text);
    memcpy(text, data, size);
    text[size] = '\0';
    free(data);
    return text;
}

static void assert_contains(const char *text, const char *expected)
{
    if (!strstr(text, expected)) {
        fail_msg("\"%s\" is not in:\n%s", expected, text);
    }
}

static frame_state_t all_good(uint32_t frame)
{
    (void)frame;
    return FRAME_GOOD;
}

/* =============================================================================
 * Finished runs
 * ===========================================================================*/

static void test_complete_disc(void **state)
{
    iso_disc_t disc;
    iso_image_t image = {0};
    dsdpipe_track_result_t result;
    (void)state;

    iso_default_disc(&disc, FRAME_FORMAT_DSD_3_IN_14);
    iso_build(&disc, &image);
    assert_int_equal(sa_mkdir_p("private", NULL, 0755), 0);
    assert_true(iso_write(&image, "private/disc.iso", 0, 0));
    iso_free(&image);

    dsdpipe_t *pipe = dsdpipe_create();
    assert_int_equal(dsdpipe_set_source_sacd(pipe, "private/disc.iso", DSDPIPE_CHANNEL_STEREO),
                     DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_dsf(pipe, "out", true), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_wav(pipe, "out", 24, 0), DSDPIPE_OK);
    assert_int_equal(dsdpipe_set_pcm_volume(pipe, DSDPIPE_PCM_MIN_VOLUME), DSDPIPE_OK);
    /* The folder is made if it does not exist */
    assert_int_equal(dsdpipe_set_disc_log(pipe, "new/disc.log", PROGRAM), DSDPIPE_OK);
    assert_int_equal(dsdpipe_run(pipe), DSDPIPE_OK);

    assert_int_equal(dsdpipe_get_track_result(pipe, 1, &result), DSDPIPE_OK);
    assert_true(result.is_complete);
    assert_true(result.frames_total > 0);
    assert_int_equal(result.frames_done, result.frames_total);
    assert_int_equal(result.unreadable_frames, 0);
    assert_int_equal(result.undecodable_frames, 0);
    dsdpipe_destroy(pipe);

    char *log = read_log("new/disc.log");
    assert_int_equal(strncmp(log, PROGRAM ", ", strlen(PROGRAM ", ")), 0);
    assert_contains(log, "disc.iso (SACD, stereo, DSD64)\n");
    assert_contains(log, "Test artist - Test album");
    assert_contains(log, "DSF, WAV 24-bit\n");
    assert_contains(log, "Result: finished, all tracks complete\n");
    /* People share these logs */
    assert_null(strstr(log, "private"));
    free(log);
}

static frame_state_t some_damaged(uint32_t frame)
{
    if (frame == 10 || frame == 11 || frame == 40) {
        return FRAME_EMPTY;
    }
    return frame == 80 || frame == TRACK_FRAMES + 75 ? FRAME_DAMAGED : FRAME_GOOD;
}

/** Neighbouring frames are one spot; times count from the start of the track */
static void test_damaged_frames(void **state)
{
    dsdpipe_track_result_t result;
    (void)state;

    write_source(some_damaged);
    dsdpipe_t *pipe = open_source("out/album.log");
    assert_int_equal(dsdpipe_add_sink_dsf(pipe, "out", false), DSDPIPE_OK);
    assert_int_equal(dsdpipe_run(pipe), DSDPIPE_OK);

    assert_int_equal(dsdpipe_get_track_result(pipe, 1, &result), DSDPIPE_OK);
    assert_true(result.is_complete);
    assert_int_equal(result.frames_done, TRACK_FRAMES);
    assert_int_equal(result.unreadable_frames, 3);
    assert_int_equal(result.undecodable_frames, 1);
    assert_int_equal(dsdpipe_get_track_result(pipe, 2, &result), DSDPIPE_OK);
    assert_int_equal(result.unreadable_frames, 0);
    assert_int_equal(result.undecodable_frames, 1);
    dsdpipe_destroy(pipe);

    char *log = read_log("out/album.log");
    assert_contains(log, "album.dff (DSDIFF, stereo, DSD64, DST)\n");
    assert_contains(log, " 01     00:01.20  90       3 frames silent, cannot be read: "
                         "00:00.13, 00:00.53; 1 frame silent, cannot be decoded: 00:01.06\n");
    assert_contains(log, " 02     00:01.20  90       1 frame silent, cannot be decoded: "
                         "00:01.00\n");
    assert_contains(log, "Result: finished, 2 of 2 tracks with silent spots\n");
    free(log);
}

static frame_state_t every_second_empty(uint32_t frame)
{
    return frame < 40 && frame % 2 == 1 ? FRAME_EMPTY : FRAME_GOOD;
}

static void test_many_spots_are_counted(void **state)
{
    (void)state;
    write_source(every_second_empty);
    dsdpipe_t *pipe = open_source("album.log");
    assert_int_equal(dsdpipe_add_sink_dsf(pipe, "out", false), DSDPIPE_OK);
    assert_int_equal(dsdpipe_run(pipe), DSDPIPE_OK);
    dsdpipe_destroy(pipe);

    char *log = read_log("album.log");
    assert_contains(log, "20 frames silent, cannot be read: 00:00.01, ");
    assert_contains(log, ", 00:00.20 and 12 more\n");
    free(log);
}

/** Nobody has looked inside the frames then */
static void test_copied_dst_is_mentioned(void **state)
{
    dsdpipe_track_result_t result;
    (void)state;

    write_source(some_damaged);
    dsdpipe_t *pipe = open_source("album.log");
    assert_int_equal(dsdpipe_add_sink_dsdiff(pipe, "out", true, false, false), DSDPIPE_OK);
    assert_int_equal(dsdpipe_run(pipe), DSDPIPE_OK);
    assert_int_equal(dsdpipe_get_track_result(pipe, 1, &result), DSDPIPE_OK);
    assert_int_equal(result.unreadable_frames, 3);
    assert_int_equal(result.undecodable_frames, 0);
    dsdpipe_destroy(pipe);

    char *log = read_log("album.log");
    assert_contains(log, "DSDIFF with DST\n");
    assert_contains(log, "without decoding");
    free(log);
}

/* =============================================================================
 * Runs that end early
 * ===========================================================================*/

static int cancel_run(const dsdpipe_progress_t *progress, void *userdata)
{
    (void)userdata;
    return progress->frames_done > 0;
}

static void test_cancelled_run(void **state)
{
    dsdpipe_track_result_t result;
    (void)state;

    write_source(all_good);
    dsdpipe_t *pipe = open_source("album.log");
    assert_int_equal(dsdpipe_add_sink_dsf(pipe, "out", false), DSDPIPE_OK);
    dsdpipe_set_progress_callback(pipe, cancel_run, NULL);
    assert_int_equal(dsdpipe_run(pipe), DSDPIPE_ERROR_CANCELLED);

    assert_int_equal(dsdpipe_get_track_result(pipe, 1, &result), DSDPIPE_OK);
    assert_false(result.is_complete);
    assert_uint_in_range(result.frames_done, 1, TRACK_FRAMES - 1);
    assert_int_equal(dsdpipe_get_track_result(pipe, 2, &result), DSDPIPE_OK);
    assert_false(result.is_complete);
    assert_int_equal(result.frames_done, 0);
    dsdpipe_destroy(pipe);

    char *log = read_log("album.log");
    assert_contains(log, "incomplete, ends at 00:00.");
    assert_contains(log, " 02     -         -        not converted\n");
    assert_contains(log, "Result: cancelled\n");
    free(log);
}

static void test_failed_run(void **state)
{
    static const uint8_t blocker[] = "a file, not a folder";
    (void)state;

    write_source(all_good);
    write_file("blocker", blocker, sizeof(blocker));
    dsdpipe_t *pipe = open_source("album.log");
    assert_int_equal(dsdpipe_add_sink_dsf(pipe, "blocker/out", false), DSDPIPE_OK);
    const int result = dsdpipe_run(pipe);
    assert_int_not_equal(result, DSDPIPE_OK);
    dsdpipe_destroy(pipe);

    char *log = read_log("album.log");
    assert_contains(log, "Result: failed, ");
    assert_contains(log, dsdpipe_error_string((dsdpipe_error_t)result));
    assert_null(strstr(log, "blocker"));
    free(log);
}

/** The audio is complete, but the user asked for a log and does not get it */
static void test_log_that_cannot_be_written(void **state)
{
    dsdpipe_track_result_t result;
    size_t size;
    (void)state;

    write_source(all_good);
    dsdpipe_t *pipe = open_source("private/album.dff/album.log");
    assert_int_equal(dsdpipe_add_sink_dsf(pipe, "out", false), DSDPIPE_OK);
    assert_int_equal(dsdpipe_run(pipe), DSDPIPE_ERROR_FILE_CREATE);
    assert_non_null(strstr(dsdpipe_get_error_message(pipe), "disc log"));
    assert_int_equal(dsdpipe_get_track_result(pipe, 2, &result), DSDPIPE_OK);
    assert_true(result.is_complete);
    free(read_dsf("out/02.dsf", &size));
    assert_int_equal(size, TRACK_FRAMES * dsd_frame_bytes(DSD64_RATE, 2));
    dsdpipe_destroy(pipe);
}

/* =============================================================================
 * Reuse
 * ===========================================================================*/

static void test_results_belong_to_the_last_run(void **state)
{
    static const uint8_t second = 2;
    dsdpipe_track_result_t result;
    (void)state;

    write_source(all_good);
    dsdpipe_t *pipe = open_source("album.log");
    assert_int_equal(dsdpipe_get_track_result(pipe, 1, &result), DSDPIPE_ERROR_TRACK_NOT_FOUND);
    assert_int_equal(dsdpipe_select_tracks(pipe, &second, 1), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_dsf(pipe, "out", false), DSDPIPE_OK);
    assert_int_equal(dsdpipe_run(pipe), DSDPIPE_OK);
    assert_int_equal(dsdpipe_get_track_result(pipe, 1, &result), DSDPIPE_ERROR_TRACK_NOT_FOUND);
    assert_int_equal(dsdpipe_get_track_result(pipe, 2, &result), DSDPIPE_OK);
    assert_int_equal(remove("album.log"), 0);

    /* A reset also switches the log off */
    assert_int_equal(dsdpipe_reset(pipe), DSDPIPE_OK);
    assert_int_equal(dsdpipe_get_track_result(pipe, 2, &result), DSDPIPE_ERROR_TRACK_NOT_FOUND);
    assert_int_equal(dsdpipe_add_sink_dsf(pipe, "out", false), DSDPIPE_OK);
    assert_int_equal(dsdpipe_run(pipe), DSDPIPE_OK);
    assert_int_equal(dsdpipe_get_track_result(pipe, 1, &result), DSDPIPE_OK);
    assert_false(file_exists("album.log"));
    dsdpipe_destroy(pipe);
}

#define log_test(name) cmocka_unit_test_setup_teardown(name, enter_test_dir, leave_test_dir)

int main(void)
{
    const struct CMUnitTest tests[] = {
        log_test(test_complete_disc),
        log_test(test_damaged_frames),
        log_test(test_many_spots_are_counted),
        log_test(test_copied_dst_is_mentioned),
        log_test(test_cancelled_run),
        log_test(test_failed_run),
        log_test(test_log_that_cannot_be_written),
        log_test(test_results_belong_to_the_last_run),
    };

    return cmocka_run_group_tests_name("disc log", tests, NULL, NULL);
}
