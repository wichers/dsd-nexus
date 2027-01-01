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
 * @file test_names.c
 * @brief Names of folders and files that are made from a mask
 */

#include "dsdpipe_fixtures.h"

#include <libdsdpipe/dsdpipe.h>
#include <libsautil/mem.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <setjmp.h>
#include <cmocka.h>

#define FOLDER DSDPIPE_NAME_ALBUM_FOLDER
#define TRACK DSDPIPE_NAME_TRACK
#define MASTER DSDPIPE_NAME_EDIT_MASTER

static const dsdpipe_metadata_t s_full = {
    .album_title = (char *)"Album", .album_artist = (char *)"Band", .album_publisher = (char *)"Label",
    .catalog_number = (char *)"CAT 1", .year = 2004, .genre = (char *)"Jazz",
    .track_title = (char *)"Song", .track_performer = (char *)"Singer", .track_composer = (char *)"Composer",
    .track_songwriter = (char *)"Writer", .isrc = "NLA010400001", .track_number = 3, .track_total = 12,
    .disc_number = 1, .disc_total = 1
};

/** Nothing but the numbers that every source has */
static const dsdpipe_metadata_t s_empty = {.track_number = 3, .track_total = 12};

static void check_area(dsdpipe_name_type_t type, const char *mask,
                       const dsdpipe_metadata_t *metadata, const char *area, const char *expected)
{
    char *name = dsdpipe_make_name(type, mask, metadata, area);

    assert_non_null(name);
    assert_string_equal(name, expected);
    sa_free(name);
}

static void check(dsdpipe_name_type_t type, const char *mask, const dsdpipe_metadata_t *metadata,
                  const char *expected)
{
    check_area(type, mask, metadata, NULL, expected);
}

static void test_every_variable_has_its_text(void **state)
{
    (void)state;
    check_area(FOLDER, "%albumartist%+%album%+%year%+%catalog%+%genre%+%publisher%+%area%",
               &s_full, "Stereo", "Band+Album+2004+CAT 1+Jazz+Label+Stereo");
    check(TRACK, "%track%+%totaltracks%+%title%+%artist%+%composer%+%lyricist%+%isrc%", &s_full,
          "03+12+Song+Singer+Composer+Writer+NLA010400001");
    check(TRACK, "%TRACK% %Title%", &s_full, "03 Song");
    check(TRACK, "%track% %album%", &s_full, "03 Album");
}

static void test_lists_every_variable(void **state)
{
    bool is_track_only = false;
    size_t count = 0;
    (void)state;

    for (const char *name; (name = dsdpipe_get_name_variable(count, &is_track_only)); count++) {
        char mask[64];
        snprintf(mask, sizeof(mask), "%%track%%%%%s%%", name);
        assert_int_equal(dsdpipe_check_name_mask(TRACK, mask, NULL, 0), DSDPIPE_MASK_OK);
        snprintf(mask, sizeof(mask), "%%%s%%", name);
        assert_int_equal(dsdpipe_check_name_mask(FOLDER, mask, NULL, 0),
                         is_track_only ? DSDPIPE_MASK_TRACK_VARIABLE : DSDPIPE_MASK_OK);
        assert_true(dsdpipe_mask_has_variable(mask, name));
    }
    assert_true(count > 0);
    assert_null(dsdpipe_get_name_variable(count, NULL));
}

static void test_parts_without_text_are_left_out(void **state)
{
    static const struct {
        const char *mask;
        const char *with_album;     /* Of an album that only has a title */
    } cases[] = {
        {"%album% (%year%)", "Album"},
        {"(%year%) %album%", "Album"},
        {"%year% %album%", "Album"},
        {"%album% %year% x", "Album x"},
        {"%album% (%year%) [%catalog%] {%genre%}", "Album"},
        {"%album% (%year%) [SACD]", "Album [SACD]"},
        {"%album% [%catalog% (%year%)]", "Album"},
        {"%album% (%year% - %genre%)", "Album"},
        {"%album% (Remaster - %year%)", "Album (Remaster)"},
        {"%albumartist% - %album%", "Album"},
        {"%album% - %year% - %genre%", "Album"},
        {"%year% - %album% - %genre%", "Album"},
        {"%album% (%year%) - Live", "Album - Live"},
        {"%album% - Live (%year%)", "Album - Live"},
        {"%album% - (%year%)", "Album"},
        {"%genre%/%album%", "Album"},
        {"%album%/Disc %disc%", "Album"},
        {"%genre%/%album%/%year% %catalog%", "Album"},
        {"SACD/%album%", "SACD/Album"},
        {"%album% (", "Album ("},
        {"%album% )x(", "Album )x("},
    };
    const dsdpipe_metadata_t album = {.album_title = (char *)"Album"};
    (void)state;

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        check(FOLDER, cases[i].mask, &album, cases[i].with_album);
    }
    check(FOLDER, "%albumartist%/%album% (%year%) [%catalog%]", &s_full,
          "Band/Album (2004) [CAT 1]");
}

static void test_names_without_any_text(void **state)
{
    dsdpipe_metadata_t metadata = s_empty;
    (void)state;

    check(FOLDER, "%albumartist%/%album% (%year%)", &metadata, "Unknown Album");
    check(MASTER, "%album%", &metadata, "Unknown Album");
    check(TRACK, "%track% - %title%", &metadata, "03 - Track 3");
    check(TRACK, "%track% - %artist% - %title%", &metadata, "03 - Track 3");
    metadata.album_artist = (char *)"Band";
    check(FOLDER, "%album%", &metadata, "Band");
    check(TRACK, "%track% - %artist% - %title%", &metadata, "03 - Band");
    check(TRACK, "%track% - %title%", &metadata, "03 - Track 3");
}

static void test_values_cannot_make_folders(void **state)
{
    dsdpipe_metadata_t metadata = s_full;
    (void)state;

    metadata.album_title = (char *)"A/B\\C: D?";
    metadata.track_title = (char *)"../../x";
    check(FOLDER, "%albumartist%/%album%", &metadata, "Band/A_B_C_ D_");
    check(TRACK, "%track% %title%", &metadata, "03 _.._x");
    metadata.album_title = (char *)"..";
    check(FOLDER, "%albumartist%/%album%", &metadata, "Band/untitled");

    check(FOLDER, "/%album%//x/", &s_full, "Album/x");
    check(FOLDER, "%albumartist%\\%album%", &s_full, "Band/Album");
    check(FOLDER, "../../%album%", &s_full, "untitled/untitled/Album");
    check(FOLDER, "C:/%album%?", &s_full, "C_/Album_");
}

static void test_first_of_several_artists(void **state)
{
    dsdpipe_metadata_t metadata = s_full;
    (void)state;

    metadata.album_artist = (char *)"One; Two";
    metadata.track_performer = NULL;
    metadata.track_composer = (char *)"Three, Four";
    check(TRACK, "%track% %artist% %albumartist% %composer%", &metadata, "03 One One Three");
}

static void test_discs_of_a_set(void **state)
{
    dsdpipe_metadata_t metadata = s_full;
    (void)state;

    metadata.disc_total = 2;
    check(FOLDER, "%albumartist%/%album%", &metadata, "Band/Album (disc 1-2)");
    check(MASTER, "%album%", &metadata, "Album (disc 1-2)");
    check(FOLDER, "%album%/Disc %disc%", &metadata, "Album/Disc 1");
    check(MASTER, "%album% %disc%", &metadata, "Album 1");
    check(TRACK, "%disc%%track%", &metadata, "103");
    metadata.disc_number = 0;
    check(FOLDER, "%album%", &metadata, "Album");
}

/** The number of the track is what keeps two names apart */
static void test_long_texts_are_shortened(void **state)
{
    char text[601];
    dsdpipe_metadata_t metadata = s_full;
    char *name;
    (void)state;

    for (size_t i = 0; i < sizeof(text) - 1; i += 2) {
        memcpy(text + i, "\xC3\xA9", 2);
    }
    text[sizeof(text) - 1] = '\0';
    metadata.album_title = metadata.track_title = metadata.genre = text;
    metadata.disc_total = 2;

    name = dsdpipe_make_name(TRACK, "%album% %genre% %title% %track%", &metadata, NULL);
    assert_non_null(name);
    assert_true(strlen(name) <= 240);
    assert_string_equal(name + strlen(name) - 3, " 03");
    assert_int_equal((strlen(name) - 5) % 2, 0);
    sa_free(name);

    name = dsdpipe_make_name(FOLDER, "%genre%/%album% %genre%", &metadata, NULL);
    assert_non_null(name);
    assert_true(strlen(strrchr(name, '/') + 1) <= 240);
    assert_string_equal(name + strlen(name) - 11, " (disc 1-2)");
    sa_free(name);
}

static void test_percent_sign_is_text(void **state)
{
    (void)state;
    check(FOLDER, "100% %album%", &s_full, "100% Album");
    check(FOLDER, "%album% 50%", &s_full, "Album 50%");
    check(FOLDER, "%%album%%", &s_full, "%Album%");
}

static void test_finds_what_is_wrong(void **state)
{
    static const struct {
        dsdpipe_name_type_t type;
        const char *mask;
        dsdpipe_mask_problem_t problem;
        const char *variable;
    } cases[] = {
        {FOLDER, DSDPIPE_DEFAULT_ALBUM_MASK, DSDPIPE_MASK_OK, ""},
        {TRACK, DSDPIPE_DEFAULT_TRACK_MASK, DSDPIPE_MASK_OK, ""},
        {MASTER, DSDPIPE_DEFAULT_EDIT_MASTER_MASK, DSDPIPE_MASK_OK, ""},
        {FOLDER, "Music", DSDPIPE_MASK_OK, ""},
        {FOLDER, NULL, DSDPIPE_MASK_EMPTY, ""},
        {FOLDER, "", DSDPIPE_MASK_EMPTY, ""},
        {FOLDER, " / ", DSDPIPE_MASK_EMPTY, ""},
        {FOLDER, "%album% %titel%", DSDPIPE_MASK_UNKNOWN_VARIABLE, "titel"},
        {FOLDER, "%album% %title%", DSDPIPE_MASK_TRACK_VARIABLE, "title"},
        {MASTER, "%track%", DSDPIPE_MASK_TRACK_VARIABLE, "track"},
        {TRACK, "%title%", DSDPIPE_MASK_NO_TRACK, ""},
        {TRACK, "%album%/%track%", DSDPIPE_MASK_HAS_FOLDER, ""},
        {MASTER, "a\\b", DSDPIPE_MASK_HAS_FOLDER, ""},
    };
    char variable[32], small[4], long_mask[DSDPIPE_MAX_NAME_MASK + 2];
    (void)state;

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        assert_int_equal(dsdpipe_check_name_mask(cases[i].type, cases[i].mask, variable,
                                                 sizeof(variable)), cases[i].problem);
        assert_string_equal(variable, cases[i].variable);
        if (cases[i].problem != DSDPIPE_MASK_OK) {
            assert_null(dsdpipe_make_name(cases[i].type, cases[i].mask, &s_full, NULL));
        }
    }
    dsdpipe_check_name_mask(FOLDER, "%titel%", small, sizeof(small));
    assert_string_equal(small, "tit");

    memset(long_mask, 'a', sizeof(long_mask) - 1);
    long_mask[sizeof(long_mask) - 1] = '\0';
    assert_int_equal(dsdpipe_check_name_mask(FOLDER, long_mask, NULL, 0), DSDPIPE_MASK_TOO_LONG);
    long_mask[DSDPIPE_MAX_NAME_MASK] = '\0';
    assert_int_equal(dsdpipe_check_name_mask(FOLDER, long_mask, NULL, 0), DSDPIPE_MASK_OK);
}

/** The largest result that a mask can have */
static void test_mask_full_of_variables(void **state)
{
    char text[200], mask[DSDPIPE_MAX_NAME_MASK + 1] = "%track%";
    dsdpipe_metadata_t metadata = s_full;
    char *name;
    (void)state;

    memset(text, 'x', sizeof(text) - 1);
    text[sizeof(text) - 1] = '\0';
    metadata.track_title = text;
    while (strlen(mask) + strlen("%title%") < sizeof(mask)) {
        strcat(mask, "%title%");
    }
    name = dsdpipe_make_name(TRACK, mask, &metadata, NULL);
    assert_non_null(name);
    assert_true(strlen(name) <= 240);
    assert_memory_equal(name, "03x", 3);
    sa_free(name);
}

static void check_and_free(char *name, const char *expected)
{
    assert_non_null(name);
    assert_string_equal(name, expected);
    sa_free(name);
}

static void test_formats(void **state)
{
    dsdpipe_metadata_t metadata = s_full;
    (void)state;

    check_and_free(dsdpipe_get_track_filename(&metadata, DSDPIPE_TRACK_NUM_ONLY), "03");
    check_and_free(dsdpipe_get_track_filename(&metadata, DSDPIPE_TRACK_NUM_TITLE), "03 - Song");
    check_and_free(dsdpipe_get_track_filename(&metadata, DSDPIPE_TRACK_NUM_ARTIST_TITLE),
                   "03 - Singer - Song");
    check_and_free(dsdpipe_get_album_path(&metadata, DSDPIPE_ALBUM_ARTIST_TITLE), "Band - Album");
    metadata.disc_total = 2;
    check_and_free(dsdpipe_get_album_dir(&metadata, DSDPIPE_ALBUM_TITLE_ONLY), "Album (disc 1-2)");
#ifdef _WIN32
    check_and_free(dsdpipe_get_album_path(&metadata, DSDPIPE_ALBUM_TITLE_ONLY), "Album\\Disc 1");
#else
    check_and_free(dsdpipe_get_album_path(&metadata, DSDPIPE_ALBUM_TITLE_ONLY), "Album/Disc 1");
#endif
}

static void test_outputs_use_the_masks(void **state)
{
    const size_t frame_bytes = dsd_frame_bytes(DSD64_RATE, 2);
    uint8_t *dsd = make_noise(6 * frame_bytes, 1);
    const marker_t markers[] = {
        {MARK_TRACK_START, 0}, {MARK_TRACK_START, 2 * DSD64_RATE / FRAME_RATE}
    };
    dsdpipe_t *pipe = dsdpipe_create();
    char *cue;
    (void)state;

    write_dff_audio("album.dff", DSD64_RATE, 2, false, dsd, 6, markers, 2);
    free(dsd);
    assert_non_null(pipe);
    assert_int_equal(dsdpipe_set_source_dsdiff(pipe, "album.dff"), DSDPIPE_OK);
    assert_int_equal(dsdpipe_select_all_tracks(pipe), DSDPIPE_OK);
    assert_int_equal(dsdpipe_set_track_name_mask(pipe, "%area% %track%"), DSDPIPE_OK);
    assert_int_equal(dsdpipe_set_edit_master_mask(pipe, "Master [%area%]"), DSDPIPE_OK);
    /* A wrong mask changes nothing */
    assert_int_equal(dsdpipe_set_track_name_mask(pipe, "%title%"), DSDPIPE_ERROR_INVALID_ARG);
    assert_int_equal(dsdpipe_set_edit_master_mask(pipe, "a/b"), DSDPIPE_ERROR_INVALID_ARG);

    assert_int_equal(dsdpipe_add_sink_dsf(pipe, "out", false), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_dsdiff(pipe, "out", false, false, false), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_dsdiff(pipe, "out", false, true, false), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_wav(pipe, "out", 16, 0), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_id3(pipe, "out", true), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_cue_tracks(pipe, "out/album.cue", "dsf"), DSDPIPE_OK);
    /* Only for the outputs that come after it */
    assert_int_equal(dsdpipe_set_track_filename_format(pipe, DSDPIPE_TRACK_NUM_ONLY), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_dsf(pipe, "later", false), DSDPIPE_OK);
    assert_int_equal(dsdpipe_run(pipe), DSDPIPE_OK);
    dsdpipe_destroy(pipe);

    assert_true(file_exists("out/Stereo 01.dsf"));
    assert_true(file_exists("out/Stereo 02.dff"));
    assert_true(file_exists("out/Stereo 02.wav"));
    assert_true(file_exists("out/Stereo 02.id3"));
    assert_true(file_exists("out/Master [Stereo].dff"));
    assert_true(file_exists("later/02.dsf"));
    cue = read_text("out/album.cue");
    assert_non_null(strstr(cue, "\"Stereo 02.dsf\""));
    free(cue);
}

static void test_names_of_areas(void **state)
{
    dsdpipe_format_t format = {.channel_count = 2};
    (void)state;

    assert_string_equal(dsdpipe_get_area_name(&format), "Stereo");
    format.channel_count = 5;
    assert_string_equal(dsdpipe_get_area_name(&format), "Multi-channel");
    format.channel_count = 1;
    assert_null(dsdpipe_get_area_name(&format));
}

int main(void)
{
    const struct CMUnitTest tests[] = {
        cmocka_unit_test(test_every_variable_has_its_text),
        cmocka_unit_test(test_lists_every_variable),
        cmocka_unit_test(test_parts_without_text_are_left_out),
        cmocka_unit_test(test_names_without_any_text),
        cmocka_unit_test(test_values_cannot_make_folders),
        cmocka_unit_test(test_first_of_several_artists),
        cmocka_unit_test(test_discs_of_a_set),
        cmocka_unit_test(test_long_texts_are_shortened),
        cmocka_unit_test(test_percent_sign_is_text),
        cmocka_unit_test(test_finds_what_is_wrong),
        cmocka_unit_test(test_mask_full_of_variables),
        cmocka_unit_test(test_formats),
        cmocka_unit_test(test_names_of_areas),
        cmocka_unit_test_setup_teardown(test_outputs_use_the_masks, enter_test_dir, leave_test_dir),
    };
    return cmocka_run_group_tests(tests, NULL, NULL);
}
