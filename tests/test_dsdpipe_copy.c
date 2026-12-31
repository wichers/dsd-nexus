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
 * @file test_dsdpipe_copy.c
 * @brief Converting a disc while it is copied to an image
 */

#include "dsdpipe_fixtures.h"
#include "dsf_expected.h"
#include "gated_input.h"

#include <libdsdpipe/dsdpipe.h>
#include <libsautil/sa_threads.h>

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <setjmp.h>
#include <cmocka.h>
#ifdef __linux__
#include <unistd.h>
#endif

#define NO_TIMEOUT 60000

static const iso_track_t s_stereo_tracks[] = {
    {.pause = 3, .frames = 150, .title = "First"}, {.frames = 40, .title = "Second"}
};
static const iso_track_t s_multichannel_tracks[] = {
    {.frames = 12, .title = "First"}, {.frames = 8, .title = "Second"}
};
static iso_image_t s_image;

static int build_disc(void **state)
{
    iso_disc_t disc;

    (void)state;
    iso_default_disc(&disc, FRAME_FORMAT_DSD_3_IN_14);
    disc.stereo.tracks = s_stereo_tracks;
    disc.stereo.track_count = 2;
    disc.stereo.get_frame = dsf_expected_dsd_frame;
    disc.multichannel = disc.stereo;
    disc.multichannel.channels = 6;
    disc.multichannel.format = FRAME_FORMAT_DST;
    disc.multichannel.tracks = s_multichannel_tracks;
    disc.multichannel.get_frame = dsf_expected_dst_frame;
    disc.stereo.opaque = &disc.stereo;
    disc.multichannel.opaque = &disc.multichannel;
    iso_build(&disc, &s_image);
    return 0;
}

static int free_disc(void **state)
{
    (void)state;
    iso_free(&s_image);
    return 0;
}

/** Holds back the end of the stereo audio, and so the whole multi-channel area */
static gate_t *hold_end_of_stereo(void)
{
    return gate_create(&s_image, s_image.stereo.audio_end - 200, s_image.stereo.audio_end);
}

static dsdpipe_t *open_copy(sacd_copy_t *copy, dsdpipe_channel_type_t area)
{
    dsdpipe_t *pipe = dsdpipe_create();

    assert_non_null(pipe);
    dsdpipe_set_track_filename_format(pipe, DSDPIPE_TRACK_NUM_ONLY);
    assert_int_equal(dsdpipe_set_source_sacd_input(pipe, sacd_copy_open_input(copy), "copy.iso",
                                                   area), DSDPIPE_OK);
    return pipe;
}

/* ---- Running on a thread ---- */

typedef struct {
    dsdpipe_t *pipe;
    thrd_t thread;
    atomic_uint frames;
    int result;
} run_t;

static int count_frames(const dsdpipe_progress_t *progress, void *userdata)
{
    atomic_store(&((run_t *)userdata)->frames, (unsigned)progress->all_frames_done);
    return 0;
}

static int run_pipe(void *arg)
{
    run_t *run = arg;

    run->result = dsdpipe_run(run->pipe);
    return 0;
}

static void start_run(run_t *run, dsdpipe_t *pipe)
{
    memset(run, 0, sizeof(*run));
    run->pipe = pipe;
    dsdpipe_set_progress_callback(pipe, count_frames, run);
    assert_int_equal(thrd_create(&run->thread, run_pipe, run), thrd_success);
}

static int end_run(run_t *run)
{
    thrd_join(run->thread, NULL);
    dsdpipe_destroy(run->pipe);
    return run->result;
}

static void assert_equal_files(const char *folder, const char *other, const char *name)
{
    char path[64], other_path[64];
    size_t size, other_size;

    snprintf(path, sizeof(path), "%s/%s", folder, name);
    snprintf(other_path, sizeof(other_path), "%s/%s", other, name);
    uint8_t *data = read_file(path, &size);
    uint8_t *other_data = read_file(other_path, &other_size);
    assert_int_equal(size, other_size);
    assert_memory_equal(data, other_data, size);
    free(data);
    free(other_data);
}

/** Convert an area of the finished image as usual */
static void convert_image(const char *path, const char *folder, dsdpipe_channel_type_t area)
{
    dsdpipe_t *pipe = dsdpipe_create();

    dsdpipe_set_track_filename_format(pipe, DSDPIPE_TRACK_NUM_ONLY);
    assert_int_equal(dsdpipe_set_source_sacd(pipe, path, area), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_dsf(pipe, folder, true), DSDPIPE_OK);
    assert_int_equal(dsdpipe_run(pipe), DSDPIPE_OK);
    dsdpipe_destroy(pipe);
}

/* ---- Tests ---- */

/** Both areas at the same time; most of the stereo audio is converted before the copy goes on */
static void test_converts_while_copying(void **state)
{
    gate_t *gate = hold_end_of_stereo();
    run_t stereo, multichannel;

    (void)state;
    sacd_copy_t *copy = sacd_copy_start(gate_open_disc(gate), "copy.iso");
    dsdpipe_t *pipe = open_copy(copy, DSDPIPE_CHANNEL_STEREO);
    assert_int_equal(dsdpipe_add_sink_dsf(pipe, "stereo", true), DSDPIPE_OK);
    start_run(&stereo, pipe);
    pipe = open_copy(copy, DSDPIPE_CHANNEL_MULTICHANNEL);
    assert_int_equal(dsdpipe_add_sink_dsf(pipe, "multichannel", true), DSDPIPE_OK);
    start_run(&multichannel, pipe);

    gate_wait_for_read(gate);
    while (atomic_load(&stereo.frames) == 0) {
        thrd_yield();
    }
    assert_false(file_exists("copy.iso"));
    gate_open(gate);
    assert_int_equal(end_run(&stereo), DSDPIPE_OK);
    assert_int_equal(end_run(&multichannel), DSDPIPE_OK);
    assert_int_equal(sacd_copy_wait(copy, NO_TIMEOUT), SACD_COPY_COMPLETE);
    sacd_copy_destroy(copy);
    gate_destroy(gate);

    assert_true(iso_write(&s_image, "disc.iso", 0, 0));
    size_t size;
    uint8_t *data = read_file("copy.iso", &size);
    assert_int_equal(size, (size_t)s_image.sectors * ISO_SECTOR);
    assert_memory_equal(data, s_image.data, size);
    free(data);
    convert_image("disc.iso", "stereo2", DSDPIPE_CHANNEL_STEREO);
    convert_image("disc.iso", "multichannel2", DSDPIPE_CHANNEL_MULTICHANNEL);
    assert_equal_files("stereo", "stereo2", "01.dsf");
    assert_equal_files("stereo", "stereo2", "02.dsf");
    assert_equal_files("multichannel", "multichannel2", "01.dsf");
    assert_equal_files("multichannel", "multichannel2", "02.dsf");
}

/** The missing audio does not become silence, although the start of the track is there */
static void test_failed_copy_fails_the_run(void **state)
{
    gate_t *gate = hold_end_of_stereo();
    run_t run;

    (void)state;
    sacd_copy_t *copy = sacd_copy_start(gate_open_disc(gate), "copy.iso");
    dsdpipe_t *pipe = open_copy(copy, DSDPIPE_CHANNEL_STEREO);
    assert_int_equal(dsdpipe_add_sink_dsf(pipe, "out", false), DSDPIPE_OK);
    start_run(&run, pipe);
    gate_wait_for_read(gate);
    while (atomic_load(&run.frames) == 0) {
        thrd_yield();
    }
    gate_fail(gate);
    assert_int_equal(end_run(&run), DSDPIPE_ERROR_READ);
    assert_int_equal(sacd_copy_wait(copy, NO_TIMEOUT), SACD_COPY_FAILED);

    /* As for a task that was behind another one */
    pipe = dsdpipe_create();
    assert_int_equal(dsdpipe_set_source_sacd_input(pipe, sacd_copy_open_input(copy), "copy.iso",
                                                   DSDPIPE_CHANNEL_STEREO),
                     DSDPIPE_ERROR_SOURCE_OPEN);
    dsdpipe_destroy(pipe);
    sacd_copy_destroy(copy);
    gate_destroy(gate);
}

/** Only the conversion ends, without waiting for the drive */
static void test_cancelled_run_leaves_the_copy(void **state)
{
    gate_t *gate = hold_end_of_stereo();
    run_t run;

    (void)state;
    sacd_copy_t *copy = sacd_copy_start(gate_open_disc(gate), "copy.iso");
    dsdpipe_t *pipe = open_copy(copy, DSDPIPE_CHANNEL_MULTICHANNEL);
    assert_int_equal(dsdpipe_add_sink_dsf(pipe, "out", false), DSDPIPE_OK);
    start_run(&run, pipe);
    gate_wait_for_read(gate);
    dsdpipe_cancel(pipe);
    assert_int_equal(end_run(&run), DSDPIPE_ERROR_CANCELLED);
    assert_int_equal(sacd_copy_wait(copy, 0), SACD_COPY_RUNNING);

    gate_open(gate);
    assert_int_equal(sacd_copy_wait(copy, NO_TIMEOUT), SACD_COPY_COMPLETE);
    sacd_copy_destroy(copy);
    gate_destroy(gate);
}

#ifdef __linux__
/** The reader waits for the copy when the output fails */
static void test_failed_output_leaves_the_copy(void **state)
{
    gate_t *gate = hold_end_of_stereo();
    run_t run;

    (void)state;
    assert_true(iso_write(&s_image, "disc.iso", 0, 0));
    convert_image("disc.iso", "out", DSDPIPE_CHANNEL_STEREO);
    assert_int_equal(remove("out/01.dsf"), 0);
    assert_int_equal(symlink("/dev/full", "out/01.dsf"), 0);

    sacd_copy_t *copy = sacd_copy_start(gate_open_disc(gate), "copy.iso");
    dsdpipe_t *pipe = open_copy(copy, DSDPIPE_CHANNEL_STEREO);
    assert_int_equal(dsdpipe_add_sink_dsf(pipe, "out", false), DSDPIPE_OK);
    start_run(&run, pipe);
    assert_int_not_equal(end_run(&run), DSDPIPE_OK);
    assert_int_equal(sacd_copy_wait(copy, 0), SACD_COPY_RUNNING);
    gate_open(gate);
    assert_int_equal(sacd_copy_wait(copy, NO_TIMEOUT), SACD_COPY_COMPLETE);
    sacd_copy_destroy(copy);
    gate_destroy(gate);
}
#endif

#define copy_test(name) cmocka_unit_test_setup_teardown(name, enter_test_dir, leave_test_dir)

int main(void)
{
    const struct CMUnitTest tests[] = {
        copy_test(test_converts_while_copying),
        copy_test(test_failed_copy_fails_the_run),
        copy_test(test_cancelled_run_leaves_the_copy),
#ifdef __linux__
        copy_test(test_failed_output_leaves_the_copy),
#endif
    };

    return cmocka_run_group_tests_name("converting while copying", tests, build_disc, free_disc);
}
