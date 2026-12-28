/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Unit tests for DSDIFF file operations using CMocka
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

#include <libdsdiff/dsdiff.h>

#include "dsdiff_types.h"
#include "dsdiff_markers.h"

#include <libsautil/mem.h>

#include <limits.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdarg.h>
#include <stddef.h>
#include <setjmp.h>
#include <cmocka.h>

#ifndef _WIN32
#include <fcntl.h>
#include <signal.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

/* =============================================================================
 * Setup and Teardown
 * ===========================================================================*/

static int group_setup(void **state)
{
    (void)state;
    return 0;
}

static int group_teardown(void **state)
{
    (void)state;
    /* Clean up test files */
    remove("test_dsd.dff");
    remove("test_dst.dff");
    remove("test_read.dff");
    remove("test_modify.dff");
    remove("test_markers.dff");
    remove("test_all_markers.dff");
    remove("test_sort_markers.dff");
    remove("test_comments.dff");
    remove("test_metadata.dff");
    remove("test_stereo.dff");
    remove("test_mc5.dff");
    remove("test_text.dff");
    remove("test_id3.dff");
    remove("test_junk.dff");
    remove("test_reuse.dff");
    remove("test_busy.dff");
    remove("test_full.dff");
    return 0;
}

/* =============================================================================
 * Test: File Creation and Opening
 * ===========================================================================*/

static void test_file_create_dsd(void **state)
{
    (void)state;
    dsdiff_t *file = NULL;
    dsdiff_timecode_t timecode;
    int ret;

    ret = dsdiff_new(&file);
    assert_int_equal(ret, DSDIFF_SUCCESS);
    assert_non_null(file);

    memset(&timecode, 0, sizeof(timecode));
    ret = dsdiff_set_start_timecode(file, &timecode);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_create(file, "test_dsd.dff", DSDIFF_AUDIO_DSD,
                        2, 1, DSDIFF_SAMPLE_FREQ_64FS);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_finalize(file);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_close(file);
    assert_int_equal(ret, DSDIFF_SUCCESS);
}

static void test_file_create_dst(void **state)
{
    (void)state;
    dsdiff_t *file = NULL;
    dsdiff_timecode_t timecode;
    int ret;

    ret = dsdiff_new(&file);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    memset(&timecode, 0, sizeof(timecode));
    timecode.hours = 1;
    timecode.minutes = 2;
    timecode.seconds = 3;
    timecode.samples = 4;
    ret = dsdiff_set_start_timecode(file, &timecode);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_create(file, "test_dst.dff", DSDIFF_AUDIO_DST,
                        2, 1, DSDIFF_SAMPLE_FREQ_64FS);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_finalize(file);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_close(file);
    assert_int_equal(ret, DSDIFF_SUCCESS);
}

static void test_file_open_for_read(void **state)
{
    (void)state;
    dsdiff_t *file = NULL;
    dsdiff_file_mode_t mode;
    int ret;

    /* First create a test file */
    ret = dsdiff_new(&file);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_create(file, "test_read.dff", DSDIFF_AUDIO_DSD,
                        1, 1, DSDIFF_SAMPLE_FREQ_64FS);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    dsdiff_finalize(file);
    dsdiff_close(file);

    /* Now open for reading */
    ret = dsdiff_new(&file);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_open(file, "test_read.dff");
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_get_open_mode(file, &mode);
    assert_int_equal(ret, DSDIFF_SUCCESS);
    assert_int_equal(mode, DSDIFF_FILE_MODE_READ);

    ret = dsdiff_close(file);
    assert_int_equal(ret, DSDIFF_SUCCESS);
}

static void test_file_open_for_modify(void **state)
{
    (void)state;
    dsdiff_t *file = NULL;
    dsdiff_file_mode_t mode;
    int ret;

    /* First create a test file */
    ret = dsdiff_new(&file);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_create(file, "test_modify.dff", DSDIFF_AUDIO_DSD,
                        1, 1, DSDIFF_SAMPLE_FREQ_64FS);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    dsdiff_finalize(file);
    dsdiff_close(file);

    /* Now open for modification */
    ret = dsdiff_new(&file);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_modify(file, "test_modify.dff");
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_get_open_mode(file, &mode);
    assert_int_equal(ret, DSDIFF_SUCCESS);
    assert_int_equal(mode, DSDIFF_FILE_MODE_MODIFY);

    ret = dsdiff_finalize(file);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_close(file);
    assert_int_equal(ret, DSDIFF_SUCCESS);
}

/* =============================================================================
 * Test: Marker Operations
 * ===========================================================================*/

static void test_marker_write_and_read(void **state)
{
    (void)state;
    dsdiff_t *file = NULL;
    dsdiff_marker_t marker_in, marker_out;
    char marker_text[] = "Test Marker";
    int ret, nr_markers;

    ret = dsdiff_new(&file);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_create(file, "test_markers.dff", DSDIFF_AUDIO_DSD,
                        1, 1, DSDIFF_SAMPLE_FREQ_64FS);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    memset(&marker_in, 0, sizeof(marker_in));
    marker_in.time.hours = 1;
    marker_in.time.minutes = 2;
    marker_in.time.seconds = 3;
    marker_in.time.samples = 4;
    marker_in.offset = -5;
    marker_in.mark_channel = (dsdiff_mark_channel_t)2;
    marker_in.mark_type = DSDIFF_MARK_TRACK_START;
    marker_in.track_flags = DSDIFF_TRACK_FLAG_TMF2_MUTE;
    marker_in.text_length = (uint32_t) strlen(marker_text);
    marker_in.marker_text = marker_text;

    ret = dsdiff_add_dsd_marker(file, &marker_in);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    dsdiff_finalize(file);
    dsdiff_close(file);

    /* Read markers back */
    ret = dsdiff_new(&file);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_open(file, "test_markers.dff");
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_get_dsd_marker_count(file, &nr_markers);
    assert_int_equal(ret, DSDIFF_SUCCESS);
    assert_int_equal(nr_markers, 1);

    memset(&marker_out, 0, sizeof(marker_out));
    ret = dsdiff_get_dsd_marker(file, 0, &marker_out);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    assert_int_equal(marker_out.time.hours, 1);
    assert_int_equal(marker_out.time.minutes, 2);
    assert_int_equal(marker_out.time.seconds, 3);
    assert_int_equal(marker_out.time.samples, 4);
    assert_int_equal(marker_out.mark_type, DSDIFF_MARK_TRACK_START);

    assert_int_equal(marker_out.offset, -5);
    assert_int_equal(marker_out.mark_channel, 2);
    assert_int_equal(marker_out.track_flags, DSDIFF_TRACK_FLAG_TMF2_MUTE);
    assert_int_equal(marker_out.text_length, strlen(marker_text));
    assert_string_equal(marker_out.marker_text, marker_text);
    sa_free(marker_out.marker_text);

    assert_int_equal(dsdiff_get_dsd_marker(file, 1, &marker_out), DSDIFF_ERROR_NO_MARKER);
    assert_int_equal(dsdiff_get_dsd_marker(file, -1, &marker_out), DSDIFF_ERROR_NO_MARKER);

    dsdiff_close(file);
}

static void test_marker_all_types(void **state)
{
    (void)state;
    dsdiff_t *file = NULL;
    dsdiff_marker_t marker;
    char text1[] = "noflags";
    char text2[] = "MUTE4";
    char text3[] = "Mute1";
    char text4[] = "Mute2";
    char text5[] = "Mute3";
    int ret, nr_markers;

    ret = dsdiff_new(&file);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_create(file, "test_all_markers.dff", DSDIFF_AUDIO_DSD,
                        1, 1, DSDIFF_SAMPLE_FREQ_64FS);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    memset(&marker, 0, sizeof(marker));
    marker.time.hours = 1;
    marker.time.minutes = 2;
    marker.time.seconds = 3;
    marker.time.samples = 4;

    /* Marker 1: Track Start, no flags */
    marker.track_flags = DSDIFF_TRACK_FLAG_NONE;
    marker.mark_channel = DSDIFF_MARK_CHANNEL_ALL;
    marker.mark_type = DSDIFF_MARK_TRACK_START;
    marker.text_length = sizeof(text1) - 1;
    marker.marker_text = text1;
    ret = dsdiff_add_dsd_marker(file, &marker);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    /* Marker 2: Track Stop, MUTE4 */
    marker.mark_channel = (dsdiff_mark_channel_t)1;
    marker.mark_type = DSDIFF_MARK_TRACK_STOP;
    marker.text_length = sizeof(text2) - 1;
    marker.marker_text = text2;
    marker.track_flags = DSDIFF_TRACK_FLAG_TMF4_MUTE;
    ret = dsdiff_add_dsd_marker(file, &marker);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    /* Marker 3: Program Start, MUTE1 */
    marker.mark_type = DSDIFF_MARK_PROGRAM_START;
    marker.text_length = sizeof(text3) - 1;
    marker.marker_text = text3;
    marker.track_flags = DSDIFF_TRACK_FLAG_TMF1_MUTE;
    ret = dsdiff_add_dsd_marker(file, &marker);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    /* Marker 4: Index, MUTE2 */
    marker.mark_type = DSDIFF_MARK_INDEX;
    marker.text_length = sizeof(text4) - 1;
    marker.marker_text = text4;
    marker.track_flags = DSDIFF_TRACK_FLAG_TMF2_MUTE;
    ret = dsdiff_add_dsd_marker(file, &marker);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    /* Marker 5: Index, MUTE3 */
    marker.mark_type = DSDIFF_MARK_INDEX;
    marker.text_length = sizeof(text5) - 1;
    marker.marker_text = text5;
    marker.track_flags = DSDIFF_TRACK_FLAG_TMF3_MUTE;
    ret = dsdiff_add_dsd_marker(file, &marker);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    dsdiff_finalize(file);
    dsdiff_close(file);

    /* Read back and verify count */
    ret = dsdiff_new(&file);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_open(file, "test_all_markers.dff");
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_get_dsd_marker_count(file, &nr_markers);
    assert_int_equal(ret, DSDIFF_SUCCESS);
    assert_int_equal(nr_markers, 5);

    static const struct {
        dsdiff_mark_type_t type;
        dsdiff_track_flags_t flags;
        const char *text;
    } expected[5] = {
        { DSDIFF_MARK_TRACK_START, DSDIFF_TRACK_FLAG_NONE, "noflags" },
        { DSDIFF_MARK_TRACK_STOP, DSDIFF_TRACK_FLAG_TMF4_MUTE, "MUTE4" },
        { DSDIFF_MARK_PROGRAM_START, DSDIFF_TRACK_FLAG_TMF1_MUTE, "Mute1" },
        { DSDIFF_MARK_INDEX, DSDIFF_TRACK_FLAG_TMF2_MUTE, "Mute2" },
        { DSDIFF_MARK_INDEX, DSDIFF_TRACK_FLAG_TMF3_MUTE, "Mute3" },
    };
    for (int i = 0; i < 5; i++) {
        ret = dsdiff_get_dsd_marker(file, i, &marker);
        assert_int_equal(ret, DSDIFF_SUCCESS);
        assert_int_equal(marker.mark_type, expected[i].type);
        assert_int_equal(marker.track_flags, expected[i].flags);
        assert_string_equal(marker.marker_text, expected[i].text);
        sa_free(marker.marker_text);
    }

    dsdiff_close(file);
}

static void test_marker_sort(void **state)
{
    (void)state;
    dsdiff_t *file = NULL;
    dsdiff_marker_t marker, retrieved;
    int ret, nr_markers;

    ret = dsdiff_new(&file);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_create(file, "test_sort_markers.dff", DSDIFF_AUDIO_DSD,
                        1, 1, DSDIFF_SAMPLE_FREQ_64FS);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    /* Add markers in non-chronological order */
    memset(&marker, 0, sizeof(marker));
    marker.mark_channel = DSDIFF_MARK_CHANNEL_ALL;
    marker.mark_type = DSDIFF_MARK_TRACK_START;
    marker.track_flags = DSDIFF_TRACK_FLAG_NONE;
    marker.marker_text = NULL;
    marker.text_length = 0;

    marker.time.seconds = 30;
    dsdiff_add_dsd_marker(file, &marker);

    marker.time.seconds = 10;
    dsdiff_add_dsd_marker(file, &marker);

    marker.time.seconds = 20;
    dsdiff_add_dsd_marker(file, &marker);

    dsdiff_finalize(file);
    dsdiff_close(file);

    /* Open for modification and sort */
    ret = dsdiff_new(&file);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_modify(file, "test_sort_markers.dff");
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_sort_dsd_markers(file, DSDIFF_MARKER_SORT_TIMESTAMP);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    dsdiff_finalize(file);
    dsdiff_close(file);

    /* Read back and verify order */
    ret = dsdiff_new(&file);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_open(file, "test_sort_markers.dff");
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_get_dsd_marker_count(file, &nr_markers);
    assert_int_equal(ret, DSDIFF_SUCCESS);
    assert_int_equal(nr_markers, 3);

    memset(&retrieved, 0, sizeof(retrieved));
    ret = dsdiff_get_dsd_marker(file, 0, &retrieved);
    assert_int_equal(ret, DSDIFF_SUCCESS);
    assert_int_equal(retrieved.time.seconds, 10);

    memset(&retrieved, 0, sizeof(retrieved));
    ret = dsdiff_get_dsd_marker(file, 1, &retrieved);
    assert_int_equal(ret, DSDIFF_SUCCESS);
    assert_int_equal(retrieved.time.seconds, 20);

    memset(&retrieved, 0, sizeof(retrieved));
    ret = dsdiff_get_dsd_marker(file, 2, &retrieved);
    assert_int_equal(ret, DSDIFF_SUCCESS);
    assert_int_equal(retrieved.time.seconds, 30);

    dsdiff_close(file);
}

/* =============================================================================
 * Test: Comment Operations
 * ===========================================================================*/

static void test_comment_write_and_read(void **state)
{
    (void)state;
    dsdiff_t *file = NULL;
    dsdiff_comment_t comment_in, comment_out;
    char comment_text[] = "Test Comment";
    int ret, nr_comments;

    ret = dsdiff_new(&file);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_create(file, "test_comments.dff", DSDIFF_AUDIO_DSD,
                        1, 1, DSDIFF_SAMPLE_FREQ_64FS);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    memset(&comment_in, 0, sizeof(comment_in));
    comment_in.year = 2025;
    comment_in.month = 1;
    comment_in.day = 15;
    comment_in.hour = 10;
    comment_in.minute = 30;
    comment_in.comment_type = 0;
    comment_in.comment_ref = 0;
    comment_in.text_length = (uint32_t) strlen(comment_text);
    comment_in.text = comment_text;

    ret = dsdiff_add_comment(file, &comment_in);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    dsdiff_finalize(file);
    dsdiff_close(file);

    /* Read comment back */
    ret = dsdiff_new(&file);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_open(file, "test_comments.dff");
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_get_comment_count(file, &nr_comments);
    assert_int_equal(ret, DSDIFF_SUCCESS);
    assert_int_equal(nr_comments, 1);

    memset(&comment_out, 0, sizeof(comment_out));
    ret = dsdiff_get_comment(file, 0, &comment_out);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    assert_int_equal(comment_out.year, 2025);
    assert_int_equal(comment_out.month, 1);
    assert_int_equal(comment_out.day, 15);
    assert_int_equal(comment_out.hour, 10);
    assert_int_equal(comment_out.minute, 30);
    assert_int_equal(comment_out.text_length, strlen(comment_text));
    assert_string_equal(comment_out.text, comment_text);

    dsdiff_close(file);
}

/* =============================================================================
 * Test: Metadata Operations
 * ===========================================================================*/

static void test_metadata_artist_title_emid(void **state)
{
    (void)state;
    dsdiff_t *file = NULL;
    char artist_in[] = "Test Artist";
    char title_in[] = "Test Title";
    char emid_in[] = "TEST-EMID-12345";
    char artist_out[256];
    char title_out[256];
    char emid_out[256];
    uint32_t size;
    int ret, has_artist, has_title, has_emid;

    ret = dsdiff_new(&file);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_create(file, "test_metadata.dff", DSDIFF_AUDIO_DSD,
                        1, 1, DSDIFF_SAMPLE_FREQ_64FS);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_set_disc_artist(file, artist_in);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_set_disc_title(file, title_in);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_set_emid(file, emid_in);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    dsdiff_finalize(file);
    dsdiff_close(file);

    /* Read metadata back */
    ret = dsdiff_new(&file);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_open(file, "test_metadata.dff");
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_has_disc_artist(file, &has_artist);
    assert_int_equal(ret, DSDIFF_SUCCESS);
    assert_true(has_artist != 0);

    size = sizeof(artist_out);
    ret = dsdiff_get_disc_artist(file, &size, artist_out);
    assert_int_equal(ret, DSDIFF_SUCCESS);
    assert_string_equal(artist_out, artist_in);

    ret = dsdiff_has_disc_title(file, &has_title);
    assert_int_equal(ret, DSDIFF_SUCCESS);
    assert_true(has_title != 0);

    size = sizeof(title_out);
    ret = dsdiff_get_disc_title(file, &size, title_out);
    assert_int_equal(ret, DSDIFF_SUCCESS);
    assert_string_equal(title_out, title_in);

    ret = dsdiff_has_emid(file, &has_emid);
    assert_int_equal(ret, DSDIFF_SUCCESS);
    assert_true(has_emid != 0);

    size = sizeof(emid_out);
    ret = dsdiff_get_emid(file, &size, emid_out);
    assert_int_equal(ret, DSDIFF_SUCCESS);
    assert_string_equal(emid_out, emid_in);

    dsdiff_close(file);
}

/* =============================================================================
 * Test: Channel Configuration
 * ===========================================================================*/

static void test_channel_stereo(void **state)
{
    (void)state;
    dsdiff_t *file = NULL;
    dsdiff_channel_id_t chan_ids_out[2];
    uint16_t channel_count;
    int ret;

    ret = dsdiff_new(&file);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_create(file, "test_stereo.dff", DSDIFF_AUDIO_DSD,
                        2, 1, DSDIFF_SAMPLE_FREQ_64FS);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    dsdiff_finalize(file);
    dsdiff_close(file);

    /* Read back and verify */
    ret = dsdiff_new(&file);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_open(file, "test_stereo.dff");
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_get_channel_count(file, &channel_count);
    assert_int_equal(ret, DSDIFF_SUCCESS);
    assert_int_equal(channel_count, 2);

    ret = dsdiff_get_channel_ids(file, chan_ids_out);
    assert_int_equal(ret, DSDIFF_SUCCESS);
    assert_int_equal(chan_ids_out[0], DSDIFF_CHAN_SLFT);
    assert_int_equal(chan_ids_out[1], DSDIFF_CHAN_SRGT);

    dsdiff_close(file);
}

static void test_channel_multichannel(void **state)
{
    (void)state;
    dsdiff_t *file = NULL;
    dsdiff_channel_id_t chan_ids_out[5];
    uint16_t channel_count;
    int ret;

    ret = dsdiff_new(&file);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_create(file, "test_mc5.dff", DSDIFF_AUDIO_DSD,
                        5, 1, DSDIFF_SAMPLE_FREQ_64FS);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    dsdiff_finalize(file);
    dsdiff_close(file);

    /* Read back and verify */
    ret = dsdiff_new(&file);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_open(file, "test_mc5.dff");
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_get_channel_count(file, &channel_count);
    assert_int_equal(ret, DSDIFF_SUCCESS);
    assert_int_equal(channel_count, 5);

    ret = dsdiff_get_channel_ids(file, chan_ids_out);
    assert_int_equal(ret, DSDIFF_SUCCESS);
    assert_int_equal(chan_ids_out[0], DSDIFF_CHAN_MLFT);
    assert_int_equal(chan_ids_out[1], DSDIFF_CHAN_MRGT);
    assert_int_equal(chan_ids_out[2], DSDIFF_CHAN_C);
    assert_int_equal(chan_ids_out[3], DSDIFF_CHAN_LS);
    assert_int_equal(chan_ids_out[4], DSDIFF_CHAN_RS);

    dsdiff_close(file);
}

/* =============================================================================
 * Test: Binary and Text Metadata Limits
 * ===========================================================================*/

static void test_text_getters_respect_the_buffer(void **state)
{
    (void)state;
    dsdiff_t *file = NULL;
    char text[8];
    uint32_t length;
    int size;

    assert_int_equal(dsdiff_new(&file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_create(file, "test_text.dff", DSDIFF_AUDIO_DSD, 1, 1,
                                   DSDIFF_SAMPLE_FREQ_64FS), DSDIFF_SUCCESS);

    length = sizeof(text);
    assert_int_equal(dsdiff_get_disc_title(file, &length, text), DSDIFF_ERROR_NO_TITLE);
    assert_int_equal(dsdiff_set_disc_title(file, "replaced"), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_set_disc_title(file, "A long title"), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_has_disc_title(file, &size), DSDIFF_SUCCESS);
    assert_int_equal(size, sizeof("A long title"));

    memset(text, 'x', sizeof(text));
    length = 7;
    assert_int_equal(dsdiff_get_disc_title(file, &length, text), DSDIFF_SUCCESS);
    assert_string_equal(text, "A long");
    assert_int_equal(length, 7);
    assert_int_equal(text[7], 'x');

    length = 0;
    assert_int_equal(dsdiff_get_disc_title(file, &length, text), DSDIFF_ERROR_BUFFER_TOO_SMALL);
    dsdiff_close(file);
}

static void test_id3_and_manufacturer(void **state)
{
    (void)state;
    static const uint8_t album[] = "ID3 album", first[] = "ID3 one", third[] = "ID3 three";
    dsdiff_manufacturer_t manf_in = { .man_id = "ABCD", .data_size = 5, .data = (uint8_t *)"12345" };
    dsdiff_manufacturer_t manf_out;
    dsdiff_t *file = NULL;
    uint8_t *tag;
    uint32_t size, count;

    assert_int_equal(dsdiff_new(&file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_create(file, "test_id3.dff", DSDIFF_AUDIO_DSD, 1, 1,
                                   DSDIFF_SAMPLE_FREQ_64FS), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_get_id3_tag(file, &tag, &size), DSDIFF_SUCCESS);
    assert_null(tag);
    assert_int_equal(size, 0);

    assert_int_equal(dsdiff_set_id3_tag(file, first, sizeof(first)), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_set_id3_tag(file, album, sizeof(album)), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_set_track_id3_tag(file, UINT32_MAX, first, sizeof(first)),
                     DSDIFF_ERROR_TRACK_INDEX_INVALID);
    assert_int_equal(dsdiff_set_track_id3_tag(file, 1, third, sizeof(third)), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_get_track_id3_tag(file, 0, &tag, &size), DSDIFF_ERROR_NO_TRACK_ID3);
    assert_int_equal(dsdiff_set_track_id3_tag(file, 0, first, sizeof(first)), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_set_manufacturer(file, &manf_in), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_finalize(file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_close(file), DSDIFF_SUCCESS);

    assert_int_equal(dsdiff_new(&file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_open(file, "test_id3.dff"), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_get_id3_tag(file, &tag, &size), DSDIFF_SUCCESS);
    assert_int_equal(size, sizeof(album));
    assert_memory_equal(tag, album, size);
    assert_int_equal(dsdiff_get_track_id3_count(file, &count), DSDIFF_SUCCESS);
    assert_int_equal(count, 2);
    assert_int_equal(dsdiff_get_track_id3_tag(file, 1, &tag, &size), DSDIFF_SUCCESS);
    assert_int_equal(size, sizeof(third));
    assert_memory_equal(tag, third, size);
    sa_free(tag);
    assert_int_equal(dsdiff_get_manufacturer(file, &manf_out), DSDIFF_SUCCESS);
    assert_memory_equal(manf_out.man_id, "ABCD", 4);
    assert_int_equal(manf_out.data_size, 5);
    assert_memory_equal(manf_out.data, "12345", 5);
    dsdiff_close(file);
}

/* Only the order of the chunks tells which track a tag belongs to */
static void test_tracks_without_id3(void **state)
{
    (void)state;
    static const uint8_t third[] = "ID3 three";
    dsdiff_t *file = NULL;
    uint8_t *tag;
    uint32_t size, count;

    for (uint32_t last = 2; last <= 3; last++) {
        assert_int_equal(dsdiff_new(&file), DSDIFF_SUCCESS);
        assert_int_equal(dsdiff_create(file, "test_gaps.dff", DSDIFF_AUDIO_DSD, 1, 1,
                                       DSDIFF_SAMPLE_FREQ_64FS), DSDIFF_SUCCESS);
        assert_int_equal(dsdiff_set_track_id3_tag(file, 0, third, 2), DSDIFF_SUCCESS);
        assert_int_equal(dsdiff_set_track_id3_tag(file, last, third, 2), DSDIFF_SUCCESS);
        assert_int_equal(dsdiff_set_track_id3_tag(file, 2, third, sizeof(third)), DSDIFF_SUCCESS);
        assert_int_equal(dsdiff_clear_track_id3_tag(file, 0), DSDIFF_SUCCESS);
        if (last > 2) {
            assert_int_equal(dsdiff_clear_track_id3_tag(file, last), DSDIFF_SUCCESS);
        }
        assert_int_equal(dsdiff_finalize(file), DSDIFF_SUCCESS);
        assert_int_equal(dsdiff_close(file), DSDIFF_SUCCESS);

        assert_int_equal(dsdiff_new(&file), DSDIFF_SUCCESS);
        assert_int_equal(dsdiff_open(file, "test_gaps.dff"), DSDIFF_SUCCESS);
        assert_int_equal(dsdiff_get_id3_tag(file, &tag, &size), DSDIFF_SUCCESS);
        assert_null(tag);
        assert_int_equal(size, 0);
        assert_int_equal(dsdiff_get_track_id3_count(file, &count), DSDIFF_SUCCESS);
        assert_int_equal(count, 3);
        for (uint32_t i = 0; i < 2; i++) {
            assert_int_equal(dsdiff_get_track_id3_tag(file, i, &tag, &size),
                             DSDIFF_ERROR_NO_TRACK_ID3);
        }
        assert_int_equal(dsdiff_get_track_id3_tag(file, 2, &tag, &size), DSDIFF_SUCCESS);
        assert_int_equal(size, sizeof(third));
        assert_memory_equal(tag, third, size);
        sa_free(tag);
        dsdiff_close(file);
    }
}

/* =============================================================================
 * Test: Handle Lifecycle After Failures
 * ===========================================================================*/

static void test_failed_open_keeps_the_handle(void **state)
{
    (void)state;
    dsdiff_t *file = NULL;
    dsdiff_file_mode_t mode;

    assert_int_equal(dsdiff_new(&file), DSDIFF_SUCCESS);
    assert_int_not_equal(dsdiff_open(file, "does-not-exist.dff"), DSDIFF_SUCCESS);
    assert_int_not_equal(dsdiff_modify(file, "does-not-exist.dff"), DSDIFF_SUCCESS);

    FILE *f = fopen("test_junk.dff", "wb");
    assert_non_null(f);
    fputs("This is not a DSDIFF file", f);
    fclose(f);
    assert_int_equal(dsdiff_open(file, "test_junk.dff"), DSDIFF_ERROR_INVALID_FILE);
    assert_int_equal(dsdiff_get_open_mode(file, &mode), DSDIFF_SUCCESS);
    assert_int_equal(mode, DSDIFF_FILE_MODE_CLOSED);

    /* The same handle still works */
    assert_int_equal(dsdiff_create(file, "test_reuse.dff", DSDIFF_AUDIO_DSD, 2, 1,
                                   DSDIFF_SAMPLE_FREQ_64FS), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_finalize(file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_close(file), DSDIFF_SUCCESS);
}

static void test_failed_create_keeps_the_handle(void **state)
{
    (void)state;
    dsdiff_t *file = NULL;
    dsdiff_file_mode_t mode;

    assert_int_equal(dsdiff_new(&file), DSDIFF_SUCCESS);
    assert_int_not_equal(dsdiff_create(file, "no-such-dir/x.dff", DSDIFF_AUDIO_DSD, 2, 1,
                                       DSDIFF_SAMPLE_FREQ_64FS), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_create(file, "x.dff", DSDIFF_AUDIO_UNKNOWN, 2, 1,
                                   DSDIFF_SAMPLE_FREQ_64FS), DSDIFF_ERROR_INVALID_ARG);
    assert_int_equal(dsdiff_create(file, "x.dff", DSDIFF_AUDIO_DSD, 0, 1,
                                   DSDIFF_SAMPLE_FREQ_64FS), DSDIFF_ERROR_INVALID_CHANNELS);
    assert_int_equal(dsdiff_create(file, "x.dff", DSDIFF_AUDIO_DSD, 2, 1, 0),
                     DSDIFF_ERROR_INVALID_ARG);
    assert_int_equal(dsdiff_get_open_mode(file, &mode), DSDIFF_SUCCESS);
    assert_int_equal(mode, DSDIFF_FILE_MODE_CLOSED);
    assert_int_equal(dsdiff_finalize(file), DSDIFF_ERROR_NOT_OPEN);
    assert_int_equal(dsdiff_close(file), DSDIFF_SUCCESS);
}

static void test_open_handle_refuses_another_file(void **state)
{
    (void)state;
    dsdiff_t *file = NULL;
    uint64_t size;
    uint32_t written;

    assert_int_equal(dsdiff_new(&file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_create(file, "test_busy.dff", DSDIFF_AUDIO_DSD, 2, 1,
                                   DSDIFF_SAMPLE_FREQ_64FS), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_create(file, "x.dff", DSDIFF_AUDIO_DST, 6, 1,
                                   DSDIFF_SAMPLE_FREQ_128FS), DSDIFF_ERROR_ALREADY_OPEN);
    assert_int_equal(dsdiff_open(file, "test_busy.dff"), DSDIFF_ERROR_ALREADY_OPEN);
    assert_int_equal(dsdiff_modify(file, "test_busy.dff"), DSDIFF_ERROR_ALREADY_OPEN);

    assert_int_equal(dsdiff_write_dsd_data(file, (const uint8_t *)"abcd", 4, &written), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_finalize(file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_close(file), DSDIFF_SUCCESS);

    assert_int_equal(dsdiff_new(&file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_open(file, "test_busy.dff"), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_get_dsd_data_size(file, &size), DSDIFF_SUCCESS);
    assert_int_equal(size, 4);
    dsdiff_close(file);
}

#ifndef _WIN32
static void test_disk_full_is_reported(void **state)
{
    (void)state;
    dsdiff_t *file = NULL;
    static uint8_t data[4096];
    uint32_t written;
    int ret = DSDIFF_SUCCESS;
    struct rlimit old_limit, limit;
    void (*old_handler)(int) = signal(SIGXFSZ, SIG_IGN);

    assert_int_equal(getrlimit(RLIMIT_FSIZE, &old_limit), 0);
    limit = old_limit;
    limit.rlim_cur = 10000;
    assert_int_equal(setrlimit(RLIMIT_FSIZE, &limit), 0);

    int created = dsdiff_new(&file) == DSDIFF_SUCCESS &&
                  dsdiff_create(file, "test_full.dff", DSDIFF_AUDIO_DSD, 2, 1,
                                DSDIFF_SAMPLE_FREQ_64FS) == DSDIFF_SUCCESS;
    for (int i = 0; i < 3 && ret == DSDIFF_SUCCESS; i++) {
        ret = dsdiff_write_dsd_data(file, data, sizeof(data), &written);
    }
    if (ret == DSDIFF_SUCCESS) {
        ret = dsdiff_finalize(file);
    }
    dsdiff_close(file);

    setrlimit(RLIMIT_FSIZE, &old_limit);
    signal(SIGXFSZ, old_handler);

    assert_true(created);
    assert_int_equal(ret, DSDIFF_ERROR_WRITE_FAILED);
}

/* Files cannot grow past size until allow_all_sizes() */
static struct rlimit g_old_limit;

static void limit_file_size(const char *path)
{
    struct stat st;
    struct rlimit limit;

    assert_int_equal(stat(path, &st), 0);
    assert_int_equal(getrlimit(RLIMIT_FSIZE, &g_old_limit), 0);
    signal(SIGXFSZ, SIG_IGN);
    limit = g_old_limit;
    limit.rlim_cur = (rlim_t)st.st_size;
    assert_int_equal(setrlimit(RLIMIT_FSIZE, &limit), 0);
}

static void allow_all_sizes(void)
{
    assert_int_equal(setrlimit(RLIMIT_FSIZE, &g_old_limit), 0);
    signal(SIGXFSZ, SIG_DFL);
}

/* The failed write took audio with it that was reported as written */
static void test_lost_audio_is_not_forgotten(void **state)
{
    (void)state;
    static uint8_t data[1000];
    uint32_t written;

    for (int fail_in_finalize = 0; fail_in_finalize < 2; fail_in_finalize++) {
        dsdiff_t *file = NULL;
        int ret = DSDIFF_SUCCESS;

        assert_int_equal(dsdiff_new(&file), DSDIFF_SUCCESS);
        assert_int_equal(dsdiff_create(file, "test_full.dff", DSDIFF_AUDIO_DSD, 2, 1,
                                       DSDIFF_SAMPLE_FREQ_64FS), DSDIFF_SUCCESS);
        for (int i = 0; i < 50; i++)
            assert_int_equal(dsdiff_write_dsd_data(file, data, sizeof(data), &written), DSDIFF_SUCCESS);

        limit_file_size("test_full.dff");
        if (fail_in_finalize) {
            ret = dsdiff_finalize(file);
        } else {
            for (int i = 0; i < 1000 && ret == DSDIFF_SUCCESS; i++)
                ret = dsdiff_write_dsd_data(file, data, sizeof(data), &written);
        }
        allow_all_sizes();
        assert_int_equal(ret, DSDIFF_ERROR_WRITE_FAILED);

        assert_int_equal(dsdiff_write_dsd_data(file, data, sizeof(data), &written),
                         DSDIFF_ERROR_WRITE_FAILED);
        assert_int_equal(written, 0);
        assert_int_equal(dsdiff_finalize(file), DSDIFF_ERROR_WRITE_FAILED);
        assert_int_equal(dsdiff_close(file), DSDIFF_ERROR_WRITE_FAILED);
    }
}

/* The audio of an existing file is safe, so its metadata can be written again */
static void test_modify_can_be_retried(void **state)
{
    (void)state;
    static uint8_t data[1000];
    static char title[20000];
    char title_read[sizeof(title)];
    uint32_t written, length = sizeof(title_read);
    dsdiff_t *file = NULL;

    memset(title, 'x', sizeof(title) - 1);
    assert_int_equal(dsdiff_new(&file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_create(file, "test_full.dff", DSDIFF_AUDIO_DSD, 2, 1,
                                   DSDIFF_SAMPLE_FREQ_64FS), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_write_dsd_data(file, data, sizeof(data), &written), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_finalize(file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_close(file), DSDIFF_SUCCESS);

    assert_int_equal(dsdiff_new(&file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_modify(file, "test_full.dff"), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_set_disc_title(file, title), DSDIFF_SUCCESS);
    limit_file_size("test_full.dff");
    int ret = dsdiff_finalize(file);
    allow_all_sizes();
    assert_int_equal(ret, DSDIFF_ERROR_WRITE_FAILED);
    assert_int_equal(dsdiff_finalize(file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_close(file), DSDIFF_SUCCESS);

    assert_int_equal(dsdiff_new(&file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_open(file, "test_full.dff"), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_get_disc_title(file, &length, title_read), DSDIFF_SUCCESS);
    assert_string_equal(title_read, title);
    dsdiff_close(file);
}

/* A part of the file cannot be read for a moment */
static void test_failed_read_can_be_retried(void **state)
{
    (void)state;
    static uint8_t data[60000], read[sizeof(data)], blob[2 * sizeof(data)];
    uint32_t count;
    dsdiff_t *file = NULL;

    for (size_t i = 0; i < sizeof(data); i++)
        data[i] = (uint8_t)(i * 7 + i / 256);
    assert_int_equal(dsdiff_new(&file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_create(file, "test_full.dff", DSDIFF_AUDIO_DSD, 2, 1,
                                   DSDIFF_SAMPLE_FREQ_64FS), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_write_dsd_data(file, data, sizeof(data), &count), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_finalize(file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_close(file), DSDIFF_SUCCESS);

    int fd = open("test_full.dff", O_RDWR);
    assert_true(fd >= 0);
    ssize_t size = pread(fd, blob, sizeof(blob), 0);
    assert_true(size > (ssize_t)sizeof(data));

    assert_int_equal(dsdiff_new(&file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_open(file, "test_full.dff"), DSDIFF_SUCCESS);
    assert_int_equal(ftruncate(fd, size / 2), 0);
    assert_int_equal(dsdiff_read_dsd_data(file, read, sizeof(read), &count), DSDIFF_ERROR_READ_FAILED);
    assert_int_equal(count, 0);
    assert_int_equal(pwrite(fd, blob, (size_t)size, 0), size);
    close(fd);

    assert_int_equal(dsdiff_read_dsd_data(file, read, sizeof(read), &count), DSDIFF_SUCCESS);
    assert_int_equal(count, sizeof(read));
    assert_memory_equal(read, data, sizeof(data));
    dsdiff_close(file);
}
#endif

/* Audio written after a failed finalize still goes where the audio stopped */
static void test_audio_continues_after_failed_finalize(void **state)
{
    (void)state;
    static uint8_t data[1000], read[2 * sizeof(data)];
    dsdiff_marker_t marker = {0};
    uint32_t count;
    dsdiff_t *file = NULL;

    memset(data, 0xaa, sizeof(data));
    marker.marker_text = (char *)"a marker";
    marker.text_length = 8;
    assert_int_equal(dsdiff_new(&file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_create(file, "test_full.dff", DSDIFF_AUDIO_DSD, 2, 1,
                                   DSDIFF_SAMPLE_FREQ_64FS), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_add_dsd_marker(file, &marker), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_write_dsd_data(file, data, sizeof(data), &count), DSDIFF_SUCCESS);

    sa_max_alloc(1);
    int ret = dsdiff_finalize(file);
    sa_max_alloc(INT_MAX);
    assert_int_equal(ret, DSDIFF_ERROR_OUT_OF_MEMORY);

    assert_int_equal(dsdiff_write_dsd_data(file, data, sizeof(data), &count), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_finalize(file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_close(file), DSDIFF_SUCCESS);

    assert_int_equal(dsdiff_new(&file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_modify(file, "test_full.dff"), DSDIFF_SUCCESS); /* can be read as well */
    assert_int_equal(dsdiff_read_dsd_data(file, read, sizeof(read), &count), DSDIFF_SUCCESS);
    assert_int_equal(count, sizeof(read));
    for (size_t i = 0; i < sizeof(read); i++)
        assert_int_equal(read[i], 0xaa);
    assert_int_equal(dsdiff_read_dsd_data(file, read, 1, &count), DSDIFF_ERROR_END_OF_DATA);
    dsdiff_close(file);
}

static void test_dsd_calls_refuse_dst(void **state)
{
    (void)state;
    static const uint8_t frame[10] = {1};
    uint8_t buffer[10];
    uint32_t count;
    dsdiff_t *file = NULL;

    assert_int_equal(dsdiff_new(&file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_create(file, "test_full.dff", DSDIFF_AUDIO_DST, 2, 1,
                                   DSDIFF_SAMPLE_FREQ_64FS), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_write_dst_frame(file, frame, sizeof(frame)), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_finalize(file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_close(file), DSDIFF_SUCCESS);

    assert_int_equal(dsdiff_new(&file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_open(file, "test_full.dff"), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_read_dsd_data(file, buffer, sizeof(buffer), &count), DSDIFF_ERROR_REQUIRES_DSD);
    assert_int_equal(dsdiff_skip_dsd_data(file, 1, &count), DSDIFF_ERROR_REQUIRES_DSD);
    assert_int_equal(dsdiff_seek_dsd_data(file, 1, DSDIFF_SEEK_SET), DSDIFF_ERROR_REQUIRES_DSD);

    /* The refused calls did not move the position */
    assert_int_equal(dsdiff_read_dst_frame(file, buffer, sizeof(buffer), &count), DSDIFF_SUCCESS);
    assert_int_equal(count, sizeof(frame));
    dsdiff_close(file);
}

/* =============================================================================
 * Main Test Runner
 * ===========================================================================*/

int main(void)
{
    const struct CMUnitTest file_creation_tests[] = {
        cmocka_unit_test(test_file_create_dsd),
        cmocka_unit_test(test_file_create_dst),
        cmocka_unit_test(test_file_open_for_read),
        cmocka_unit_test(test_file_open_for_modify),
    };

    const struct CMUnitTest marker_tests[] = {
        cmocka_unit_test(test_marker_write_and_read),
        cmocka_unit_test(test_marker_all_types),
        cmocka_unit_test(test_marker_sort),
    };

    const struct CMUnitTest comment_tests[] = {
        cmocka_unit_test(test_comment_write_and_read),
    };

    const struct CMUnitTest metadata_tests[] = {
        cmocka_unit_test(test_metadata_artist_title_emid),
    };

    const struct CMUnitTest channel_tests[] = {
        cmocka_unit_test(test_channel_stereo),
        cmocka_unit_test(test_channel_multichannel),
    };

    const struct CMUnitTest limit_tests[] = {
        cmocka_unit_test(test_text_getters_respect_the_buffer),
        cmocka_unit_test(test_id3_and_manufacturer),
        cmocka_unit_test(test_tracks_without_id3),
    };

    const struct CMUnitTest lifecycle_tests[] = {
        cmocka_unit_test(test_failed_open_keeps_the_handle),
        cmocka_unit_test(test_failed_create_keeps_the_handle),
        cmocka_unit_test(test_open_handle_refuses_another_file),
        cmocka_unit_test(test_audio_continues_after_failed_finalize),
        cmocka_unit_test(test_dsd_calls_refuse_dst),
#ifndef _WIN32
        cmocka_unit_test(test_disk_full_is_reported),
        cmocka_unit_test(test_lost_audio_is_not_forgotten),
        cmocka_unit_test(test_modify_can_be_retried),
        cmocka_unit_test(test_failed_read_can_be_retried),
#endif
    };

    int failed = 0;

    failed += cmocka_run_group_tests_name("File Creation Tests",
                                          file_creation_tests, group_setup, NULL);
    failed += cmocka_run_group_tests_name("Marker Tests",
                                          marker_tests, NULL, NULL);
    failed += cmocka_run_group_tests_name("Comment Tests",
                                          comment_tests, NULL, NULL);
    failed += cmocka_run_group_tests_name("Metadata Tests",
                                          metadata_tests, NULL, NULL);
    failed += cmocka_run_group_tests_name("Channel Tests",
                                          channel_tests, NULL, NULL);
    failed += cmocka_run_group_tests_name("Metadata Limit Tests",
                                          limit_tests, NULL, NULL);
    failed += cmocka_run_group_tests_name("Lifecycle Tests",
                                          lifecycle_tests, NULL, group_teardown);

    return failed;
}
