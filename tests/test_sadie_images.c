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
 * @file test_sadie_images.c
 * @brief Discs that SACD authoring software made of our Edit Masters, see tests/sadie
 */

#include "dsdpipe_fixtures.h"
#include "dsf_expected.h"
#include "virtual_files.h"

#ifdef HAVE_RIPPER_DAEMON
#include "ripper_daemon.h"
#endif

#include <libdsdpipe/dsdpipe.h>

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <setjmp.h>
#include <cmocka.h>

#define FRAME_BYTES 4704                /* Of one channel */
#define SIGNAL_FRAMES 7                 /* The audio repeats, to keep the images small */

static const struct {
    const char *path;
    int channels;                       /* Of the multichannel area, or 0 */
} s_images[] = {
    {SADIE_IMAGES_DIR "/dsd-3-in-14.iso", 0},
    {SADIE_IMAGES_DIR "/dsd-3-in-16-5ch.iso", 5},
    {SADIE_IMAGES_DIR "/dst-6ch.iso", 6},
};
#define IMAGE_COUNT (sizeof(s_images) / sizeof(s_images[0]))

/* In every area; there is a pause between the tracks */
static const struct {
    uint32_t start;
    uint32_t frames;
} s_tracks[] = {{0, 80}, {90, 76}};
#define TRACK_COUNT 2

static void assert_track(const char *path, int channels, int track)
{
    const size_t frame_size = (size_t)channels * FRAME_BYTES;
    uint8_t *frame = malloc(frame_size);
    size_t size;
    uint8_t *dsd = read_dsf(path, &size);

    assert_non_null(frame);
    assert_int_equal(size, s_tracks[track].frames * frame_size);
    for (uint32_t i = 0; i < s_tracks[track].frames; i++) {
        dsf_expected_signal(channels, (s_tracks[track].start + i) % SIGNAL_FRAMES, frame);
        assert_memory_equal(dsd + i * frame_size, frame, frame_size);
    }
    free(dsd);
    free(frame);
}

static void check_converted_area(const char *input, dsdpipe_channel_type_t type, int channels)
{
    static const char *const paths[] = {"out/01.dsf", "out/02.dsf"};
    dsdpipe_t *pipe = dsdpipe_create();

    assert_int_equal(dsdpipe_set_source_sacd(pipe, input, type), DSDPIPE_OK);
    assert_int_equal(dsdpipe_select_all_tracks(pipe), DSDPIPE_OK);
    assert_int_equal(dsdpipe_set_track_filename_format(pipe, DSDPIPE_TRACK_NUM_ONLY), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_dsf(pipe, "out", false), DSDPIPE_OK);
    assert_int_equal(dsdpipe_run(pipe), DSDPIPE_OK);
    dsdpipe_destroy(pipe);
    for (int track = 0; track < TRACK_COUNT; track++) {
        assert_track(paths[track], channels, track);
    }
}

static void check_converted_disc(const char *input, int multichannel)
{
    check_converted_area(input, DSDPIPE_CHANNEL_STEREO, 2);
    if (multichannel) {
        check_converted_area(input, DSDPIPE_CHANNEL_MULTICHANNEL, multichannel);
    }
}

static void test_converted_files(void **state)
{
    (void)state;
    for (size_t i = 0; i < IMAGE_COUNT; i++) {
        check_converted_disc(s_images[i].path, s_images[i].channels);
    }
}

static void test_virtual_files(void **state)
{
    (void)state;
    for (size_t i = 0; i < IMAGE_COUNT; i++) {
        sacd_vfs_ctx_t *vfs = sacd_vfs_create();

        assert_int_equal(sacd_vfs_open(vfs, s_images[i].path), SACD_VFS_OK);
        for (int track = 0; track < TRACK_COUNT; track++) {
            copy_virtual_track(vfs, "Stereo", track + 1, "virtual.dsf");
            assert_track("virtual.dsf", 2, track);
            if (s_images[i].channels) {
                copy_virtual_track(vfs, "Multi-channel", track + 1, "virtual.dsf");
                assert_track("virtual.dsf", s_images[i].channels, track);
            }
        }
        sacd_vfs_destroy(vfs);
    }
}

#ifdef HAVE_RIPPER_DAEMON
static void test_from_the_original_daemon(void **state)
{
    (void)state;
    for (size_t i = 0; i < IMAGE_COUNT; i++) {
        ripper_daemon_t daemon;

        start_ripper_daemon(&daemon, s_images[i].path);
        check_converted_disc(daemon.address, s_images[i].channels);
        stop_ripper_daemon(&daemon);
    }
}
#endif

int main(void)
{
    const struct CMUnitTest tests[] = {
#define TEST(name) cmocka_unit_test_setup_teardown(name, enter_test_dir, leave_test_dir)
        TEST(test_converted_files),
        TEST(test_virtual_files),
#ifdef HAVE_RIPPER_DAEMON
        TEST(test_from_the_original_daemon),
#endif
    };
    return cmocka_run_group_tests(tests, NULL, NULL);
}
