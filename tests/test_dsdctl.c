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
 * @file test_dsdctl.c
 * @brief Commands of dsdctl, called with their arguments
 */

#include "cli_common.h"
#include "cmd_convert.h"
#include "dsdpipe_fixtures.h"
#include "dsf_expected.h"
#include "iso_builder.h"
#include "sacd_specification.h"

#include <libsacd/sacd.h>

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <setjmp.h>
#include <cmocka.h>

#define ALBUM "out/Artist - Album"
#define LOG "Artist - Album.log"

static const iso_track_t s_tracks[] = {
    {.frames = 10, .title = "One"}, {.frames = 8, .title = "Two"}, {.frames = 6, .title = "Three"}
};

/** DST frames that cannot be decoded */
static size_t damaged_frame(void *opaque, uint32_t frame, uint8_t *data)
{
    (void)opaque;
    (void)frame;
    memset(data, 0xff, 500);
    return 500;
}

/** Write a disc, which is hybrid or not in all copies of the master TOC */
static void build_disc(const char *path, const iso_disc_t *disc, bool is_hybrid)
{
    iso_image_t image;

    iso_build(disc, &image);
    for (int i = 0; i < 3; i++) {
        master_toc_0_t *toc = (master_toc_0_t *)iso_sector(
            &image, ISO_MASTER_TOC_LSN + i * ISO_MASTER_TOC_STEP);
        toc->disc.disc_type_hybrid = is_hybrid;
    }
    assert_true(iso_write(&image, path, 0, 0));
    iso_free(&image);
}

/** Two stereo tracks and three multi-channel tracks; 0 channels leave an area out */
static void write_disc(const char *path, int stereo_channels, int multichannel_channels,
                       bool stereo_is_damaged, bool is_hybrid)
{
    iso_disc_t disc;

    iso_default_disc(&disc, stereo_is_damaged ? FRAME_FORMAT_DST : FRAME_FORMAT_DSD_3_IN_14);
    disc.album_title = "Album";
    disc.album_artist = "Artist";
    disc.stereo.tracks = s_tracks;
    disc.stereo.track_count = 2;
    disc.multichannel = disc.stereo;
    disc.multichannel.format = FRAME_FORMAT_DST;
    disc.multichannel.get_frame = dsf_expected_dst_frame;
    disc.multichannel.track_count = 3;
    disc.stereo.opaque = &disc.stereo;
    disc.multichannel.opaque = &disc.multichannel;
    if (stereo_is_damaged) {
        disc.stereo.get_frame = damaged_frame;
    }
    disc.stereo.channels = stereo_channels;
    disc.multichannel.channels = multichannel_channels;
    build_disc(path, &disc, is_hybrid);
}

/** A disc of a set with one stereo track */
static void write_disc_of_set(const char *path, int number, int count)
{
    iso_disc_t disc;

    iso_default_disc(&disc, FRAME_FORMAT_DSD_3_IN_14);
    disc.album_title = "Album";
    disc.album_artist = "Artist";
    disc.disc_number = (uint16_t)number;
    disc.disc_count = (uint16_t)count;
    disc.stereo.tracks = s_tracks;
    disc.stereo.track_count = 1;
    disc.stereo.opaque = &disc.stereo;
    build_disc(path, &disc, false);
}

/** Convert to DSF files that are named by their number */
static int convert(const char *input, const char *area, const char *tracks)
{
    const char *argv[] = {"convert", "--no-progress", "--dsf", "--track-format", "number",
                          "-a", area, "-t", tracks, input, "out", NULL};

    return cmd_convert((int)(sizeof(argv) / sizeof(argv[0])) - 1, (char **)argv);
}

/** Convert to DSF files with one more option */
static int convert_with(const char *input, const char *area, const char *option, const char *mask)
{
    const char *argv[] = {"convert", "--no-progress", "--dsf", "--track-format", "number",
                          "-a", area, option, mask, input, "out", NULL};

    return cmd_convert((int)(sizeof(argv) / sizeof(argv[0])) - 1, (char **)argv);
}

static void test_both_areas_share_the_album_folder(void **state)
{
    (void)state;
    write_disc("disc.iso", 2, 6, false, false);

    assert_int_equal(convert("disc.iso", "both", "all"), 0);
    assert_true(file_exists(ALBUM "/Stereo/02.dsf"));
    assert_false(file_exists(ALBUM "/Stereo/03.dsf"));
    assert_true(file_exists(ALBUM "/Multi-channel/03.dsf"));

    /* Again, without touching the files of the first time */
    assert_int_equal(convert("disc.iso", "both", "1"), 0);
    assert_true(file_exists(ALBUM " (1)/Stereo/01.dsf"));
    assert_true(file_exists(ALBUM " (1)/Multi-channel/01.dsf"));
    assert_false(file_exists(ALBUM " (1)/Multi-channel/02.dsf"));
}

static void test_both_areas_of_a_disc_with_one(void **state)
{
    (void)state;
    write_disc("stereo.iso", 2, 0, false, false);
    write_disc("multichannel.iso", 0, 6, false, false);

    assert_int_equal(convert("stereo.iso", "both", "all"), 0);
    assert_true(file_exists(ALBUM "/02.dsf"));
    assert_false(file_exists(ALBUM "/03.dsf"));
    assert_int_equal(convert("multichannel.iso", "both", "all"), 0);
    assert_true(file_exists(ALBUM " (1)/03.dsf"));
}

static void test_one_area_has_no_folder_of_its_own(void **state)
{
    (void)state;
    write_disc("disc.iso", 2, 6, false, false);

    assert_int_equal(convert("disc.iso", "multichannel", "all"), 0);
    assert_true(file_exists(ALBUM "/03.dsf"));
}

static void test_failed_area_does_not_hold_up_the_other(void **state)
{
    (void)state;
    write_disc("disc.iso", 2, 6, true, false);

    assert_int_not_equal(convert("disc.iso", "both", "all"), 0);
    assert_true(file_exists(ALBUM "/Multi-channel/03.dsf"));
}

static void test_wrong_options_convert_nothing(void **state)
{
    (void)state;
    write_disc("disc.iso", 2, 6, false, false);

    assert_int_not_equal(convert("disc.iso", "quadraphonic", "all"), 0);
    assert_int_not_equal(convert("disc.iso", "both", "9"), 0);
    assert_int_not_equal(convert("missing.iso", "both", "all"), 0);
    assert_false(file_exists("out"));
}

static void test_names_follow_the_masks(void **state)
{
    const char *argv[] = {"convert", "--no-progress", "--dsf", "--em", "--xml", "--cue",
                          "--disc-log", "--album-format", "%albumartist%/%album%",
                          "--track-format", "%title% [%track%]", "--em-format",
                          "%album% by %albumartist%", "disc.iso", "out", NULL};
    const int argc = (int)(sizeof(argv) / sizeof(argv[0])) - 1;

    (void)state;
    write_disc("disc.iso", 2, 0, false, false);

    assert_int_equal(cmd_convert(argc, (char **)argv), 0);
    assert_true(file_exists("out/Artist/Album/Two [02].dsf"));
    assert_true(file_exists("out/Artist/Album/Album by Artist.dff"));
    assert_true(file_exists("out/Artist/Album/Album by Artist.xml"));
    assert_true(file_exists("out/Artist/Album/Album by Artist.cue"));
    assert_true(file_exists("out/Artist/Album/Album by Artist.log"));

    /* The artist has one folder for all albums */
    assert_int_equal(cmd_convert(argc, (char **)argv), 0);
    assert_true(file_exists("out/Artist/Album (1)/Two [02].dsf"));
}

static int convert_to_wavpack(const char *audio)
{
    const char *argv[] = {"convert", "--no-progress", "-f", "wavpack", "--cue", "--disc-log",
                          "--wavpack-audio", audio, "--track-format", "number", "--album-format",
                          audio, "disc.iso", "out", NULL};

    return cmd_convert((int)(sizeof(argv) / sizeof(argv[0])) - 1, (char **)argv);
}

static void test_wavpack_audio(void **state)
{
    static const struct { const char *audio, *file, *log, *output; } choices[] = {
        {"dsd", "out/dsd/01.wv", "out/dsd/" LOG, "WavPack DSD"},
        {"dsd-fast", "out/dsd-fast/01.wv", "out/dsd-fast/" LOG, "WavPack DSD"},
        {"float", "out/float/01.wv", "out/float/" LOG, "WavPack 32-bit float"},
    };

    (void)state;
    if (!dsdpipe_has_wavpack_support()) {
        skip();
    }
    write_disc("disc.iso", 2, 0, false, false);
    for (size_t i = 0; i < sizeof(choices) / sizeof(choices[0]); i++) {
        assert_int_equal(convert_to_wavpack(choices[i].audio), 0);
        assert_true(file_exists(choices[i].file));
        char *log = read_text(choices[i].log);
        assert_non_null(strstr(log, choices[i].output));
        free(log);
    }
    assert_int_not_equal(convert_to_wavpack("mp3"), 0);
}

static void test_short_track_formats(void **state)
{
    static const struct { const char *format, *file; } formats[] = {
        {"number", ALBUM "/01.dsf"},
        {"title", ALBUM " (1)/01 - One.dsf"},
        {"artist", ALBUM " (2)/01 - Artist - One.dsf"},
    };

    (void)state;
    write_disc("disc.iso", 2, 0, false, false);
    for (size_t i = 0; i < sizeof(formats) / sizeof(formats[0]); i++) {
        assert_int_equal(convert_with("disc.iso", "stereo", "--track-format", formats[i].format),
                         0);
        assert_true(file_exists(formats[i].file));
    }
}

static void test_mask_can_have_the_area(void **state)
{
    (void)state;
    write_disc("disc.iso", 2, 6, false, false);

    assert_int_equal(convert_with("disc.iso", "both", "--album-format", "%album% [%area%]"), 0);
    assert_true(file_exists("out/Album [Stereo]/02.dsf"));
    assert_true(file_exists("out/Album [Multi-channel]/03.dsf"));
}

static void test_discs_of_a_set(void **state)
{
    (void)state;
    write_disc_of_set("one.iso", 1, 2);
    write_disc_of_set("two.iso", 2, 2);

    assert_int_equal(convert("one.iso", "stereo", "all"), 0);
    assert_int_equal(convert("two.iso", "stereo", "all"), 0);
    assert_true(file_exists(ALBUM " (disc 1-2)/01.dsf"));
    assert_true(file_exists(ALBUM " (disc 2-2)/01.dsf"));

    assert_int_equal(convert_with("one.iso", "stereo", "--album-format", "%album%/Disc %disc%"), 0);
    assert_int_equal(convert_with("two.iso", "stereo", "--album-format", "%album%/Disc %disc%"), 0);
    assert_true(file_exists("out/Album/Disc 1/01.dsf"));
    assert_true(file_exists("out/Album/Disc 2/01.dsf"));
}

static void test_wrong_masks_convert_nothing(void **state)
{
    (void)state;
    write_disc("disc.iso", 2, 0, false, false);

    assert_int_not_equal(convert_with("disc.iso", "stereo", "--album-format", "%albun%"), 0);
    assert_int_not_equal(convert_with("disc.iso", "stereo", "--album-format", "%title%"), 0);
    assert_int_not_equal(convert_with("disc.iso", "stereo", "--album-format", ""), 0);
    assert_int_not_equal(convert_with("disc.iso", "stereo", "--track-format", "%title%"), 0);
    assert_int_not_equal(convert_with("disc.iso", "stereo", "--track-format", "numbers"), 0);
    assert_int_not_equal(convert_with("disc.iso", "stereo", "--em-format", "%album%/%year%"), 0);
    assert_false(file_exists("out"));
}

static void test_reads_a_disc(void **state)
{
    cli_disc_t disc;
    sacd_t *source = sacd_create();
    sacd_copy_t *copy;

    (void)state;
    write_disc("hybrid.iso", 2, 0, false, true);
    write_disc("both.iso", 2, 6, false, false);

    assert_int_equal(cli_read_disc("hybrid.iso", NULL, &disc), 0);
    assert_true(disc.is_hybrid);
    assert_true(disc.has_stereo);
    assert_false(disc.has_multichannel);

    assert_int_equal(sacd_init(source, "both.iso", 1, 1), SACD_OK);
    copy = sacd_copy_start(source, "copy.iso");
    assert_non_null(copy);
    assert_int_equal(cli_read_disc("both.iso", copy, &disc), 0);
    assert_false(disc.is_hybrid);
    assert_true(disc.has_stereo);
    assert_true(disc.has_multichannel);
    sacd_copy_destroy(copy);

    assert_int_not_equal(cli_read_disc("missing.iso", NULL, &disc), 0);
}

int main(void)
{
    const struct CMUnitTest tests[] = {
#define TEST(name) cmocka_unit_test_setup_teardown(name, enter_test_dir, leave_test_dir)
        TEST(test_both_areas_share_the_album_folder),
        TEST(test_both_areas_of_a_disc_with_one),
        TEST(test_one_area_has_no_folder_of_its_own),
        TEST(test_failed_area_does_not_hold_up_the_other),
        TEST(test_wrong_options_convert_nothing),
        TEST(test_names_follow_the_masks),
        TEST(test_wavpack_audio),
        TEST(test_short_track_formats),
        TEST(test_mask_can_have_the_area),
        TEST(test_discs_of_a_set),
        TEST(test_wrong_masks_convert_nothing),
        TEST(test_reads_a_disc),
    };
    return cmocka_run_group_tests(tests, NULL, NULL);
}
