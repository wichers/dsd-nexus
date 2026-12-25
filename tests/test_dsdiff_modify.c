/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Unit tests for DSDIFF file modification operations using CMocka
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

#include <stdarg.h>
#include <stddef.h>
#include <setjmp.h>
#include <cmocka.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include "dff_builder.h"

#define AUDIO_SIZE 1022

static unsigned char audio_byte(int position)
{
    return (unsigned char)(position % 251);
}

static void assert_audio_intact(dsdiff_t *file)
{
    unsigned char data[AUDIO_SIZE + 1];
    uint32_t bytes_read;

    assert_int_equal(dsdiff_seek_dsd_start(file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_read_dsd_data(file, data, sizeof(data), &bytes_read), DSDIFF_SUCCESS);
    assert_int_equal(bytes_read, AUDIO_SIZE);
    for (int i = 0; i < AUDIO_SIZE; i++) {
        assert_int_equal(data[i], audio_byte(i));
    }
}

static void read_file(const char *filename, dff_blob_t *blob)
{
    FILE *f = fopen(filename, "rb");
    assert_non_null(f);
    blob->size = fread(blob->data, 1, sizeof(blob->data), f);
    assert_true(blob->size < sizeof(blob->data));
    fclose(f);
}

/* Number of times a chunk id occurs in the file; the test data contains none by itself */
static int count_id(const dff_blob_t *blob, const char *id)
{
    int count = 0;
    for (size_t i = 0; i + 4 <= blob->size; i++) {
        count += memcmp(blob->data + i, id, 4) == 0;
    }
    return count;
}

static uint64_t form_size(const dff_blob_t *blob)
{
    uint64_t size = 0;
    for (int i = 4; i < 12; i++) {
        size = size << 8 | blob->data[i];
    }
    return size;
}

static dsdiff_t *open_file(const char *filename)
{
    dsdiff_t *file = NULL;
    assert_int_equal(dsdiff_new(&file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_open(file, filename), DSDIFF_SUCCESS);
    return file;
}

static dsdiff_t *modify_file(const char *filename)
{
    dsdiff_t *file = NULL;
    assert_int_equal(dsdiff_new(&file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_modify(file, filename), DSDIFF_SUCCESS);
    return file;
}

static void add_comment(dsdiff_t *file, const char *text)
{
    dsdiff_comment_t comment = {0};
    comment.year = 2025;
    comment.text = (char *)text;
    comment.text_length = (uint32_t)strlen(text);
    assert_int_equal(dsdiff_add_comment(file, &comment), DSDIFF_SUCCESS);
}

/* =============================================================================
 * Helper: Create test file for modification
 * ===========================================================================*/

static int create_test_file_with_metadata(const char *filename)
{
    dsdiff_t *file = NULL;
    dsdiff_timecode_t timecode;
    dsdiff_marker_t marker;
    dsdiff_comment_t comment;
    unsigned char data[AUDIO_SIZE];
    uint32_t bytes_written;
    char artist[] = "Original Artist";
    char title[] = "Original Title";
    char emid[] = "ORIGINAL-EMID-12345";
    char comment_text[] = "Original Comment";
    char marker_text[] = "Original Marker";
    int ret;

    ret = dsdiff_new(&file);
    if (ret != DSDIFF_SUCCESS) return ret;

    memset(&timecode, 0, sizeof(timecode));
    timecode.hours = 1;
    timecode.minutes = 2;
    timecode.seconds = 3;
    timecode.samples = 4;
    dsdiff_set_start_timecode(file, &timecode);

    ret = dsdiff_create(file, filename, DSDIFF_AUDIO_DSD,
                        2, 1, DSDIFF_SAMPLE_FREQ_64FS);
    if (ret != DSDIFF_SUCCESS) {
        dsdiff_close(file);
        return ret;
    }

    dsdiff_set_disc_artist(file, artist);
    dsdiff_set_disc_title(file, title);
    dsdiff_set_emid(file, emid);

    memset(&marker, 0, sizeof(marker));
    marker.time.hours = 0;
    marker.time.minutes = 1;
    marker.time.seconds = 30;
    marker.time.samples = 0;
    marker.mark_channel = DSDIFF_MARK_CHANNEL_ALL;
    marker.mark_type = DSDIFF_MARK_TRACK_START;
    marker.track_flags = DSDIFF_TRACK_FLAG_NONE;
    marker.text_length = (uint32_t) strlen(marker_text);
    marker.marker_text = marker_text;
    dsdiff_add_dsd_marker(file, &marker);

    memset(&comment, 0, sizeof(comment));
    comment.year = 2025;
    comment.month = 1;
    comment.day = 15;
    comment.hour = 10;
    comment.minute = 30;
    comment.comment_type = 0;
    comment.comment_ref = 0;
    comment.text_length = (uint32_t) strlen(comment_text);
    comment.text = comment_text;
    dsdiff_add_comment(file, &comment);

    for (int i = 0; i < AUDIO_SIZE; i++) {
        data[i] = audio_byte(i);
    }
    ret = dsdiff_write_dsd_data(file, data, sizeof(data), &bytes_written);
    if (ret == DSDIFF_SUCCESS) {
        ret = dsdiff_finalize(file);
    }
    dsdiff_close(file);

    return ret;
}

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
    remove("test_modify.dff");
    remove("test_modify_chans.dff");
    remove("test_modify_meta.dff");
    remove("test_modify_tc.dff");
    remove("test_add_marker.dff");
    remove("test_del_marker.dff");
    remove("test_add_comment.dff");
    remove("test_del_comment.dff");
    remove("test_modify_ls.dff");
    remove("test_no_finalize.dff");
    remove("test_twice.dff");
    remove("test_modify_dst.dff");
    remove("test_foreign.dff");
    remove("test_read_only.dff");
    return 0;
}

/* =============================================================================
 * Test: Opening for Modification
 * ===========================================================================*/

static void test_modify_open_file(void **state)
{
    (void)state;
    dsdiff_t *file = NULL;
    dsdiff_file_mode_t mode;
    int ret;

    ret = create_test_file_with_metadata("test_modify.dff");
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_new(&file);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_modify(file, "test_modify.dff");
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_get_open_mode(file, &mode);
    assert_int_equal(ret, DSDIFF_SUCCESS);
    assert_int_equal(mode, DSDIFF_FILE_MODE_MODIFY);

    assert_int_equal(dsdiff_finalize(file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_close(file), DSDIFF_SUCCESS);
}

/* =============================================================================
 * Test: Modifying Channel IDs
 * ===========================================================================*/

static void test_modify_channel_ids(void **state)
{
    (void)state;
    dsdiff_t *file = NULL;
    dsdiff_channel_id_t chan_ids_in[2], chan_ids_out[2];
    int ret;

    ret = create_test_file_with_metadata("test_modify_chans.dff");
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_new(&file);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_modify(file, "test_modify_chans.dff");
    assert_int_equal(ret, DSDIFF_SUCCESS);

    chan_ids_in[0] = DSDIFF_CHAN_C000 + 5;
    chan_ids_in[1] = DSDIFF_CHAN_SRGT;
    ret = dsdiff_set_channel_ids(file, chan_ids_in, 2);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    assert_int_equal(dsdiff_finalize(file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_close(file), DSDIFF_SUCCESS);

    /* Reopen and verify */
    ret = dsdiff_new(&file);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_open(file, "test_modify_chans.dff");
    assert_int_equal(ret, DSDIFF_SUCCESS);
    assert_audio_intact(file);

    ret = dsdiff_get_channel_ids(file, chan_ids_out);
    assert_int_equal(ret, DSDIFF_SUCCESS);
    assert_int_equal(chan_ids_out[0], DSDIFF_CHAN_C000 + 5);
    assert_int_equal(chan_ids_out[1], DSDIFF_CHAN_SRGT);

    dsdiff_close(file);
}

/* =============================================================================
 * Test: Modifying Metadata
 * ===========================================================================*/

static void test_modify_metadata(void **state)
{
    (void)state;
    dsdiff_t *file = NULL;
    char artist_out[256], title_out[256], emid_out[256];
    uint32_t size;
    int ret;

    ret = create_test_file_with_metadata("test_modify_meta.dff");
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_new(&file);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_modify(file, "test_modify_meta.dff");
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_set_disc_artist(file, "Modified Artist");
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_set_disc_title(file, "Modified Title");
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_set_emid(file, "MODIFIED-EMID");
    assert_int_equal(ret, DSDIFF_SUCCESS);

    assert_int_equal(dsdiff_finalize(file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_close(file), DSDIFF_SUCCESS);

    /* Reopen and verify */
    ret = dsdiff_new(&file);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_open(file, "test_modify_meta.dff");
    assert_int_equal(ret, DSDIFF_SUCCESS);
    assert_audio_intact(file);

    size = sizeof(artist_out);
    ret = dsdiff_get_disc_artist(file, &size, artist_out);
    assert_int_equal(ret, DSDIFF_SUCCESS);
    assert_string_equal(artist_out, "Modified Artist");

    size = sizeof(title_out);
    ret = dsdiff_get_disc_title(file, &size, title_out);
    assert_int_equal(ret, DSDIFF_SUCCESS);
    assert_string_equal(title_out, "Modified Title");

    size = sizeof(emid_out);
    ret = dsdiff_get_emid(file, &size, emid_out);
    assert_int_equal(ret, DSDIFF_SUCCESS);
    assert_string_equal(emid_out, "MODIFIED-EMID");

    dsdiff_close(file);
}

/* =============================================================================
 * Test: Modifying Timecode
 * ===========================================================================*/

static void test_modify_timecode(void **state)
{
    (void)state;
    dsdiff_t *file;
    int available;

    assert_int_equal(create_test_file_with_metadata("test_modify_tc.dff"), DSDIFF_SUCCESS);

    file = modify_file("test_modify_tc.dff");
    assert_int_equal(dsdiff_has_start_timecode(file, &available), DSDIFF_SUCCESS);
    assert_int_equal(available, 1);
    dsdiff_timecode_t timecode_in = { .hours = 50, .minutes = 40, .seconds = 30, .samples = 20 };
    assert_int_equal(dsdiff_set_start_timecode(file, &timecode_in), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_finalize(file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_close(file), DSDIFF_SUCCESS);

    file = open_file("test_modify_tc.dff");
    dsdiff_timecode_t timecode_out;
    assert_int_equal(dsdiff_get_start_timecode(file, &timecode_out), DSDIFF_SUCCESS);
    assert_int_equal(timecode_out.hours, 50);
    assert_int_equal(timecode_out.minutes, 40);
    assert_int_equal(timecode_out.seconds, 30);
    assert_int_equal(timecode_out.samples, 20);
    assert_audio_intact(file);
    dsdiff_close(file);
}

/* =============================================================================
 * Test: Adding and Deleting Markers
 * ===========================================================================*/

static void test_modify_add_marker(void **state)
{
    (void)state;
    dsdiff_t *file = NULL;
    dsdiff_marker_t marker;
    char marker_text[] = "Added Marker";
    int ret, nr_markers_before, nr_markers_after;

    ret = create_test_file_with_metadata("test_add_marker.dff");
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_new(&file);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_modify(file, "test_add_marker.dff");
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_get_dsd_marker_count(file, &nr_markers_before);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    memset(&marker, 0, sizeof(marker));
    marker.time.hours = 0;
    marker.time.minutes = 5;
    marker.time.seconds = 0;
    marker.time.samples = 0;
    marker.mark_channel = DSDIFF_MARK_CHANNEL_ALL;
    marker.mark_type = DSDIFF_MARK_INDEX;
    marker.track_flags = DSDIFF_TRACK_FLAG_NONE;
    marker.text_length = (uint32_t) strlen(marker_text);
    marker.marker_text = marker_text;
    ret = dsdiff_add_dsd_marker(file, &marker);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    assert_int_equal(dsdiff_finalize(file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_close(file), DSDIFF_SUCCESS);

    /* Reopen and verify */
    ret = dsdiff_new(&file);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_open(file, "test_add_marker.dff");
    assert_int_equal(ret, DSDIFF_SUCCESS);
    assert_audio_intact(file);

    ret = dsdiff_get_dsd_marker_count(file, &nr_markers_after);
    assert_int_equal(ret, DSDIFF_SUCCESS);
    assert_int_equal(nr_markers_after, nr_markers_before + 1);

    dsdiff_close(file);
}

static void test_modify_delete_markers(void **state)
{
    (void)state;
    dsdiff_t *file = NULL;
    int ret, nr_markers;

    ret = create_test_file_with_metadata("test_del_marker.dff");
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_new(&file);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_modify(file, "test_del_marker.dff");
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_get_dsd_marker_count(file, &nr_markers);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    while (nr_markers > 0) {
        ret = dsdiff_delete_dsd_marker(file, 0);
        assert_int_equal(ret, DSDIFF_SUCCESS);
        nr_markers--;
    }

    assert_int_equal(dsdiff_finalize(file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_close(file), DSDIFF_SUCCESS);

    /* Reopen and verify */
    ret = dsdiff_new(&file);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_open(file, "test_del_marker.dff");
    assert_int_equal(ret, DSDIFF_SUCCESS);
    assert_audio_intact(file);

    ret = dsdiff_get_dsd_marker_count(file, &nr_markers);
    assert_int_equal(ret, DSDIFF_SUCCESS);
    assert_int_equal(nr_markers, 0);

    dsdiff_close(file);
}

/* =============================================================================
 * Test: Adding and Deleting Comments
 * ===========================================================================*/

static void test_modify_add_comment(void **state)
{
    (void)state;
    dsdiff_t *file = NULL;
    dsdiff_comment_t comment;
    char comment_text[] = "Added Comment";
    int ret, nr_comments_before, nr_comments_after;

    ret = create_test_file_with_metadata("test_add_comment.dff");
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_new(&file);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_modify(file, "test_add_comment.dff");
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_get_comment_count(file, &nr_comments_before);
    assert_int_equal(ret, DSDIFF_SUCCESS);
    assert_int_equal(nr_comments_before, 1);

    memset(&comment, 0, sizeof(comment));
    comment.year = 2025;
    comment.month = 12;
    comment.day = 25;
    comment.hour = 15;
    comment.minute = 30;
    comment.comment_type = 0;
    comment.comment_ref = 0;
    comment.text_length = (uint32_t) strlen(comment_text);
    comment.text = comment_text;
    ret = dsdiff_add_comment(file, &comment);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    assert_int_equal(dsdiff_finalize(file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_close(file), DSDIFF_SUCCESS);

    /* Reopen and verify */
    ret = dsdiff_new(&file);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_open(file, "test_add_comment.dff");
    assert_int_equal(ret, DSDIFF_SUCCESS);
    assert_audio_intact(file);

    ret = dsdiff_get_comment_count(file, &nr_comments_after);
    assert_int_equal(ret, DSDIFF_SUCCESS);
    assert_int_equal(nr_comments_after, nr_comments_before + 1);

    dsdiff_close(file);
}

static void test_modify_delete_comments(void **state)
{
    (void)state;
    dsdiff_t *file = NULL;
    int ret, nr_comments;

    ret = create_test_file_with_metadata("test_del_comment.dff");
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_new(&file);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_modify(file, "test_del_comment.dff");
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_get_comment_count(file, &nr_comments);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    while (nr_comments > 0) {
        ret = dsdiff_delete_comment(file, 0);
        assert_int_equal(ret, DSDIFF_SUCCESS);
        nr_comments--;
    }

    assert_int_equal(dsdiff_finalize(file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_close(file), DSDIFF_SUCCESS);

    /* Reopen and verify */
    ret = dsdiff_new(&file);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_open(file, "test_del_comment.dff");
    assert_int_equal(ret, DSDIFF_SUCCESS);
    assert_audio_intact(file);

    ret = dsdiff_get_comment_count(file, &nr_comments);
    assert_int_equal(ret, DSDIFF_SUCCESS);
    assert_int_equal(nr_comments, 0);

    dsdiff_close(file);
}

/* =============================================================================
 * Test: Modifying Loudspeaker Configuration
 * ===========================================================================*/

static void test_modify_loudspeaker_config(void **state)
{
    (void)state;
    dsdiff_t *file;
    int available;

    assert_int_equal(create_test_file_with_metadata("test_modify_ls.dff"), DSDIFF_SUCCESS);

    file = modify_file("test_modify_ls.dff");
    assert_int_equal(dsdiff_has_loudspeaker_config(file, &available), DSDIFF_SUCCESS);
    assert_int_equal(available, 1);
    assert_int_equal(dsdiff_set_loudspeaker_config(file, DSDIFF_LS_CONFIG_MULTI5), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_finalize(file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_close(file), DSDIFF_SUCCESS);

    file = open_file("test_modify_ls.dff");
    dsdiff_loudspeaker_config_t config;
    assert_int_equal(dsdiff_get_loudspeaker_config(file, &config), DSDIFF_SUCCESS);
    assert_int_equal(config, DSDIFF_LS_CONFIG_MULTI5);
    assert_audio_intact(file);
    dsdiff_close(file);
}

/* =============================================================================
 * Test: What modifying must leave alone
 * ===========================================================================*/

static void test_modify_without_finalize_changes_nothing(void **state)
{
    (void)state;
    static dff_blob_t before, after;
    dsdiff_t *file;

    assert_int_equal(create_test_file_with_metadata("test_no_finalize.dff"), DSDIFF_SUCCESS);
    read_file("test_no_finalize.dff", &before);

    file = modify_file("test_no_finalize.dff");
    assert_int_equal(dsdiff_set_disc_title(file, "Never written"), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_close(file), DSDIFF_SUCCESS);

    read_file("test_no_finalize.dff", &after);
    assert_int_equal(after.size, before.size);
    assert_memory_equal(after.data, before.data, before.size);
}

static void test_finalize_twice(void **state)
{
    (void)state;
    static dff_blob_t once, twice;
    dsdiff_t *file;

    assert_int_equal(create_test_file_with_metadata("test_twice.dff"), DSDIFF_SUCCESS);

    file = modify_file("test_twice.dff");
    assert_int_equal(dsdiff_set_disc_title(file, "A title that is longer than the original one"),
                     DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_finalize(file), DSDIFF_SUCCESS);
    read_file("test_twice.dff", &once);
    assert_int_equal(dsdiff_finalize(file), DSDIFF_SUCCESS);
    read_file("test_twice.dff", &twice);

    assert_int_equal(once.size, twice.size);
    assert_memory_equal(once.data, twice.data, once.size);
    assert_int_equal(form_size(&twice), twice.size - 12);
    assert_int_equal(count_id(&twice, "DIIN"), 1);
    assert_int_equal(count_id(&twice, "COMT"), 1);

    /* Less metadata must make the file shorter */
    assert_int_equal(dsdiff_set_disc_title(file, "T"), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_delete_comment(file, 0), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_finalize(file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_close(file), DSDIFF_SUCCESS);
    read_file("test_twice.dff", &twice);
    assert_true(twice.size < once.size);
    assert_int_equal(form_size(&twice), twice.size - 12);
    assert_int_equal(count_id(&twice, "COMT"), 0);

    file = open_file("test_twice.dff");
    assert_audio_intact(file);
    dsdiff_close(file);
}

static void test_modify_dst_file(void **state)
{
    (void)state;
    static const uint32_t sizes[] = { 301, 500, 77 };
    dsdiff_t *file = NULL;
    unsigned char data[512], crc[4];
    uint32_t size, crc_size;
    char title[32];

    assert_int_equal(dsdiff_new(&file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_create(file, "test_modify_dst.dff", DSDIFF_AUDIO_DST, 2, 1,
                                   DSDIFF_SAMPLE_FREQ_64FS), DSDIFF_SUCCESS);
    for (int i = 0; i < 3; i++) {
        memset(data, i + 1, sizeof(data));
        memset(crc, 0xc0 + i, sizeof(crc));
        assert_int_equal(dsdiff_write_dst_frame_with_crc(file, data, sizes[i], crc, sizeof(crc)),
                         DSDIFF_SUCCESS);
    }
    assert_int_equal(dsdiff_finalize(file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_close(file), DSDIFF_SUCCESS);

    file = modify_file("test_modify_dst.dff");
    assert_int_equal(dsdiff_set_disc_title(file, "New title"), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_finalize(file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_finalize(file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_close(file), DSDIFF_SUCCESS);

    file = open_file("test_modify_dst.dff");
    size = sizeof(title);
    assert_int_equal(dsdiff_get_disc_title(file, &size, title), DSDIFF_SUCCESS);
    assert_string_equal(title, "New title");
    for (int i = 2; i >= 0; i--) {
        assert_int_equal(dsdiff_read_dst_frame_at_index_with_crc(file, (uint32_t)i, data, sizeof(data),
                                                                 &size, crc, sizeof(crc), &crc_size),
                         DSDIFF_SUCCESS);
        assert_int_equal(size, sizes[i]);
        assert_int_equal(data[0], i + 1);
        assert_int_equal(data[size - 1], i + 1);
        assert_int_equal(crc[0], 0xc0 + i);
    }
    dsdiff_close(file);
}

/* A layout this library never writes: metadata on both sides of the audio */
static void test_modify_foreign_layout(void **state)
{
    (void)state;
    static dff_blob_t blob, after;
    dsdiff_t *file;
    uint8_t *tag;
    uint32_t tag_size, count;
    char text[32];

    size_t form = dff_begin_form(&blob);
    dff_chunk(&blob, "XXXX", "front", 5);
    dff_fver(&blob);
    size_t prop = dff_begin_prop(&blob);
    dff_cmpr(&blob, "DSD ");
    dff_chunk(&blob, "ABSS", "\0\x01\x02\x03\0\0\0\x04", 8);
    dff_chnl(&blob, "SLFT", "SRGT");
    dff_chunk(&blob, "YYYY", "inside", 6);
    dff_fs(&blob, 2822400);
    dff_end(&blob, prop);
    size_t diin = dff_begin(&blob, "DIIN");
    dff_chunk(&blob, "DITI", "\0\0\0\x05" "Front", 9);
    dff_end(&blob, diin);
    dff_chunk(&blob, "ID3 ", "file", 4);
    dff_chunk(&blob, "ID3 ", "track1", 6);
    size_t audio = dff_begin(&blob, "DSD ");
    for (int i = 0; i < AUDIO_SIZE; i++) {
        uint8_t byte = audio_byte(i);
        dff_bytes(&blob, &byte, 1);
    }
    dff_end(&blob, audio);
    size_t front_size = blob.size;
    dff_chunk(&blob, "ID3 ", "track2", 6);
    dff_end(&blob, form);
    dff_save(&blob, "test_foreign.dff");

    file = modify_file("test_foreign.dff");
    /* What lies in front of the audio cannot change size */
    assert_int_equal(dsdiff_set_disc_title(file, "Longer title"), DSDIFF_ERROR_CHUNK_LOCKED);
    assert_int_equal(dsdiff_set_id3_tag(file, (const uint8_t *)"x", 1), DSDIFF_ERROR_CHUNK_LOCKED);
    assert_int_equal(dsdiff_set_track_id3_tag(file, 0, (const uint8_t *)"x", 1),
                     DSDIFF_ERROR_CHUNK_LOCKED);
    assert_int_equal(dsdiff_clear_track_id3_tag(file, 0), DSDIFF_ERROR_CHUNK_LOCKED);
    assert_int_equal(dsdiff_set_loudspeaker_config(file, DSDIFF_LS_CONFIG_STEREO),
                     DSDIFF_ERROR_NO_LSCONFIG);
    assert_int_equal(dsdiff_set_track_id3_tag(file, 1, (const uint8_t *)"changed", 7), DSDIFF_SUCCESS);
    add_comment(file, "Added");
    dsdiff_timecode_t timecode = { .hours = 9, .minutes = 8, .seconds = 7, .samples = 6 };
    assert_int_equal(dsdiff_set_start_timecode(file, &timecode), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_finalize(file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_close(file), DSDIFF_SUCCESS);

    /* Apart from the form size and the timecode, nothing up to the end of the audio moved */
    read_file("test_foreign.dff", &after);
    assert_int_equal(form_size(&after), after.size - 12);
    for (size_t i = 12; i < front_size; i++) {
        if (after.data[i] != blob.data[i]) {
            size_t abss = 0;
            while (memcmp(blob.data + abss, "ABSS", 4) != 0) abss++;
            assert_uint_in_range(i, abss + 12, abss + 19);
        }
    }

    file = open_file("test_foreign.dff");
    assert_audio_intact(file);
    tag_size = sizeof(text);
    assert_int_equal(dsdiff_get_disc_title(file, &tag_size, text), DSDIFF_SUCCESS);
    assert_string_equal(text, "Front");
    assert_int_equal(dsdiff_get_start_timecode(file, &timecode), DSDIFF_SUCCESS);
    assert_int_equal(timecode.hours, 9);
    assert_int_equal(timecode.samples, 6);
    assert_int_equal(dsdiff_get_id3_tag(file, &tag, &tag_size), DSDIFF_SUCCESS);
    assert_int_equal(tag_size, 4);
    assert_memory_equal(tag, "file", 4);
    assert_int_equal(dsdiff_get_track_id3_count(file, &count), DSDIFF_SUCCESS);
    assert_int_equal(count, 2);
    assert_int_equal(dsdiff_get_track_id3_tag(file, 1, &tag, &tag_size), DSDIFF_SUCCESS);
    assert_int_equal(tag_size, 7);
    assert_memory_equal(tag, "changed", 7);
    sa_free(tag);
    dsdiff_close(file);
}

static void test_read_mode_cannot_change_anything(void **state)
{
    (void)state;
    dsdiff_t *file;
    dsdiff_marker_t marker = {0};
    dsdiff_comment_t comment = {0};
    const dsdiff_channel_id_t ids[2] = { DSDIFF_CHAN_SLFT, DSDIFF_CHAN_SRGT };

    assert_int_equal(create_test_file_with_metadata("test_read_only.dff"), DSDIFF_SUCCESS);
    file = open_file("test_read_only.dff");
    assert_int_equal(dsdiff_finalize(file), DSDIFF_ERROR_MODE_READ_ONLY);
    assert_int_equal(dsdiff_set_disc_title(file, "x"), DSDIFF_ERROR_MODE_READ_ONLY);
    assert_int_equal(dsdiff_add_comment(file, &comment), DSDIFF_ERROR_MODE_READ_ONLY);
    assert_int_equal(dsdiff_delete_comment(file, 0), DSDIFF_ERROR_MODE_READ_ONLY);
    assert_int_equal(dsdiff_add_dsd_marker(file, &marker), DSDIFF_ERROR_MODE_READ_ONLY);
    assert_int_equal(dsdiff_delete_dsd_marker(file, 0), DSDIFF_ERROR_MODE_READ_ONLY);
    assert_int_equal(dsdiff_set_channel_ids(file, ids, 2), DSDIFF_ERROR_MODE_READ_ONLY);
    dsdiff_close(file);
}

/* =============================================================================
 * Main Test Runner
 * ===========================================================================*/

int main(void)
{
    const struct CMUnitTest file_opening_tests[] = {
        cmocka_unit_test(test_modify_open_file),
    };

    const struct CMUnitTest channel_modification_tests[] = {
        cmocka_unit_test(test_modify_channel_ids),
    };

    const struct CMUnitTest metadata_modification_tests[] = {
        cmocka_unit_test(test_modify_metadata),
        cmocka_unit_test(test_modify_timecode),
    };

    const struct CMUnitTest marker_modification_tests[] = {
        cmocka_unit_test(test_modify_add_marker),
        cmocka_unit_test(test_modify_delete_markers),
    };

    const struct CMUnitTest comment_modification_tests[] = {
        cmocka_unit_test(test_modify_add_comment),
        cmocka_unit_test(test_modify_delete_comments),
    };

    const struct CMUnitTest loudspeaker_tests[] = {
        cmocka_unit_test(test_modify_loudspeaker_config),
    };

    const struct CMUnitTest preservation_tests[] = {
        cmocka_unit_test(test_modify_without_finalize_changes_nothing),
        cmocka_unit_test(test_finalize_twice),
        cmocka_unit_test(test_modify_dst_file),
        cmocka_unit_test(test_modify_foreign_layout),
        cmocka_unit_test(test_read_mode_cannot_change_anything),
    };

    int failed = 0;

    failed += cmocka_run_group_tests_name("File Opening Tests",
                                          file_opening_tests, group_setup, NULL);
    failed += cmocka_run_group_tests_name("Channel Modification Tests",
                                          channel_modification_tests, NULL, NULL);
    failed += cmocka_run_group_tests_name("Metadata Modification Tests",
                                          metadata_modification_tests, NULL, NULL);
    failed += cmocka_run_group_tests_name("Marker Modification Tests",
                                          marker_modification_tests, NULL, NULL);
    failed += cmocka_run_group_tests_name("Comment Modification Tests",
                                          comment_modification_tests, NULL, NULL);
    failed += cmocka_run_group_tests_name("Loudspeaker Config Tests",
                                          loudspeaker_tests, NULL, NULL);
    failed += cmocka_run_group_tests_name("Preservation Tests",
                                          preservation_tests, NULL, group_teardown);

    return failed;
}
