/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Unit tests for DSDIFF file writing operations (DSD/PCM) using CMocka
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

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdarg.h>
#include <stddef.h>
#include <setjmp.h>
#include <cmocka.h>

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
    remove("test_write_mono.dff");
    remove("test_write_stereo.dff");
    remove("test_write_sectorbuf.dff");
    remove("test_write_1mb.dff");
    remove("test_write_large.dff");
    remove("test_write_invalid.dff");
    remove("test_write_custom_chan.dff");
    remove("test_write_128fs.dff");
    remove("test_write_ls.dff");
    remove("test_write_append.dff");
    return 0;
}

/* The audio of a written file must come back byte for byte */
static void assert_file_audio(const char *filename, const uint8_t *expected, uint32_t size)
{
    dsdiff_t *file = NULL;
    uint8_t *data = (uint8_t *)sa_malloc(size + 1);
    uint32_t bytes_read;

    assert_int_equal(dsdiff_new(&file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_open(file, filename), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_read_dsd_data(file, data, size + 1, &bytes_read), DSDIFF_SUCCESS);
    assert_int_equal(bytes_read, size);
    assert_memory_equal(data, expected, size);
    dsdiff_close(file);
    sa_free(data);
}

/* =============================================================================
 * Test: Create DSD/PCM File and Write Basic Data (1 channel)
 * ===========================================================================*/

static void test_write_basic_mono(void **state)
{
    (void)state;
    dsdiff_t *file = NULL;
    dsdiff_timecode_t timecode;
    dsdiff_comment_t comment;
    unsigned char *data_1, *data_2;
    unsigned long datasize = 10;
    uint32_t frames_written;
    char text[] = "abcdefghijklmnnopqrstuwxyz1234567890!@#$%^&*()_+";
    int ret;

    ret = dsdiff_new(&file);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    memset(&timecode, 0, sizeof(timecode));
    dsdiff_set_start_timecode(file, &timecode);

    ret = dsdiff_create(file, "test_write_mono.dff", DSDIFF_AUDIO_DSD,
                        1, 1, DSDIFF_SAMPLE_FREQ_64FS);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    /* Add a comment */
    memset(&comment, 0, sizeof(comment));
    comment.minute = 1;
    comment.hour = 2;
    comment.day = 3;
    comment.month = 4;
    comment.year = 5;
    comment.comment_type = 5;
    comment.comment_ref = 6;
    comment.text_length = (uint32_t) strlen(text);
    comment.text = text;
    ret = dsdiff_add_comment(file, &comment);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    /* Write data */
    data_1 = (unsigned char*)sa_malloc(1 * datasize);
    data_2 = (unsigned char*)sa_malloc(1 * datasize);
    memset(data_1, 1, 1 * datasize);
    memset(data_2, 2, 1 * datasize);

    ret = dsdiff_write_dsd_data(file, data_1, datasize, &frames_written);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    ret = dsdiff_write_dsd_data(file, data_2, datasize, &frames_written);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    sa_free(data_1);
    sa_free(data_2);

    assert_int_equal(dsdiff_finalize(file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_close(file), DSDIFF_SUCCESS);

    uint8_t expected[20];
    memset(expected, 1, 10);
    memset(expected + 10, 2, 10);
    assert_file_audio("test_write_mono.dff", expected, sizeof(expected));
}

/* =============================================================================
 * Test: Create DSD/PCM File with 2 Channels
 * ===========================================================================*/

static void test_write_basic_stereo(void **state)
{
    (void)state;
    dsdiff_t *file = NULL;
    dsdiff_timecode_t timecode;
    dsdiff_comment_t comment;
    unsigned char *data;
    unsigned long datasize = 10;
    uint32_t frames_written;
    char text1[] = "abcdefghijklmnnopqrstuwxyz1234567890!@#$%^&*()_+";
    char text2[] = "ABCDEFGHIJKLMNNOPQRSTUWXYZ\n1234567890\n!@#$%^&*()_+\n";
    int ret;

    ret = dsdiff_new(&file);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    memset(&timecode, 0, sizeof(timecode));
    timecode.hours = 1;
    timecode.minutes = 1;
    timecode.seconds = 1;
    timecode.samples = 1;
    dsdiff_set_start_timecode(file, &timecode);

    ret = dsdiff_create(file, "test_write_stereo.dff", DSDIFF_AUDIO_DSD,
                        2, 1, DSDIFF_SAMPLE_FREQ_64FS);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    /* Write data */
    data = (unsigned char*)sa_malloc(2 * datasize);
    memset(data, 1, 2 * datasize);
    ret = dsdiff_write_dsd_data(file, data, datasize, &frames_written);
    assert_int_equal(ret, DSDIFF_SUCCESS);
    sa_free(data);

    /* Add comments */
    memset(&comment, 0, sizeof(comment));
    comment.minute = 1;
    comment.hour = 2;
    comment.day = 3;
    comment.month = 4;
    comment.year = 5;
    comment.comment_type = 5;
    comment.comment_ref = 6;
    comment.text_length = (uint32_t) strlen(text1);
    comment.text = text1;
    ret = dsdiff_add_comment(file, &comment);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    memset(&comment, 0, sizeof(comment));
    comment.minute = 61;
    comment.hour = 62;
    comment.day = 63;
    comment.month = 64;
    comment.year = 65;
    comment.comment_type = 65;
    comment.comment_ref = 66;
    comment.text_length = (uint32_t) strlen(text2);
    comment.text = text2;
    ret = dsdiff_add_comment(file, &comment);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    assert_int_equal(dsdiff_finalize(file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_close(file), DSDIFF_SUCCESS);
}

/* =============================================================================
 * Test: Create DSD/PCM File with Sector Buffering
 * ===========================================================================*/

static void test_write_sector_buffered(void **state)
{
    (void)state;
    dsdiff_t *file = NULL;
    dsdiff_timecode_t timecode;
    dsdiff_comment_t comment;
    unsigned char *data;
    unsigned long datasize = 10;
    uint32_t frames_written;
    char text[] = "abcdefghijklmnnopqrstuwxyz1234567890!@#$%^&*()_+";
    int ret;

    ret = dsdiff_new(&file);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    memset(&timecode, 0, sizeof(timecode));
    dsdiff_set_start_timecode(file, &timecode);

    ret = dsdiff_create(file, "test_write_sectorbuf.dff", DSDIFF_AUDIO_DSD,
                        1, 1, DSDIFF_SAMPLE_FREQ_64FS);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    /* Add a comment */
    memset(&comment, 0, sizeof(comment));
    comment.minute = 1;
    comment.hour = 2;
    comment.day = 3;
    comment.month = 4;
    comment.year = 5;
    comment.comment_type = 5;
    comment.comment_ref = 6;
    comment.text_length = (uint32_t) strlen(text);
    comment.text = text;
    ret = dsdiff_add_comment(file, &comment);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    /* Write data */
    data = (unsigned char*)sa_malloc(1 * datasize);
    memset(data, 1, 1 * datasize);
    ret = dsdiff_write_dsd_data(file, data, datasize, &frames_written);
    assert_int_equal(ret, DSDIFF_SUCCESS);
    sa_free(data);

    assert_int_equal(dsdiff_finalize(file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_close(file), DSDIFF_SUCCESS);
}

/* =============================================================================
 * Test: Write 1MB of Data
 * ===========================================================================*/

static void test_write_1mb(void **state)
{
    (void)state;
    dsdiff_t *file = NULL;
    dsdiff_timecode_t timecode;
    unsigned char *data;
    unsigned long datasize = 1000;
    uint32_t frames_written;
    int ret;

    ret = dsdiff_new(&file);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    memset(&timecode, 0, sizeof(timecode));
    timecode.hours = 1;
    timecode.minutes = 1;
    timecode.seconds = 1;
    timecode.samples = 1;
    dsdiff_set_start_timecode(file, &timecode);

    ret = dsdiff_create(file, "test_write_1mb.dff", DSDIFF_AUDIO_DSD,
                        2, 1, DSDIFF_SAMPLE_FREQ_64FS);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    /* Write 1MB+ of data */
    data = (unsigned char*)sa_malloc(2 * datasize);
    memset(data, 1, 2 * datasize);

    for (int i = 0; i < 1001; i++) {
        ret = dsdiff_write_dsd_data(file, data, datasize, &frames_written);
        assert_int_equal(ret, DSDIFF_SUCCESS);
    }

    sa_free(data);

    assert_int_equal(dsdiff_finalize(file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_close(file), DSDIFF_SUCCESS);

    uint8_t *expected = (uint8_t *)sa_malloc(1001 * datasize);
    memset(expected, 1, 1001 * datasize);
    assert_file_audio("test_write_1mb.dff", expected, (uint32_t)(1001 * datasize));
    sa_free(expected);
}

/* =============================================================================
 * Test: Write with Invalid Timecode (Error Handling)
 * ===========================================================================*/

static void test_write_invalid_timecode(void **state)
{
    (void)state;
    dsdiff_t *file = NULL;
    dsdiff_timecode_t timecode = { .hours = 25, .minutes = 61, .seconds = 61,
                                   .samples = DSDIFF_SAMPLE_FREQ_64FS + 7 };

    assert_int_equal(dsdiff_new(&file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_set_start_timecode(file, &timecode), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_create(file, "test_write_invalid.dff", DSDIFF_AUDIO_DSD,
                                   2, 1, DSDIFF_SAMPLE_FREQ_64FS), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_finalize(file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_close(file), DSDIFF_SUCCESS);

    /* The same moment, written with every field in range */
    assert_int_equal(dsdiff_new(&file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_open(file, "test_write_invalid.dff"), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_get_start_timecode(file, &timecode), DSDIFF_SUCCESS);
    assert_int_equal(timecode.hours, 26);
    assert_int_equal(timecode.minutes, 2);
    assert_int_equal(timecode.seconds, 2);
    assert_int_equal(timecode.samples, 7);
    dsdiff_close(file);
}

/* =============================================================================
 * Test: Write with Custom Channel IDs
 * ===========================================================================*/

static void test_write_custom_channel_ids(void **state)
{
    (void)state;
    static const dsdiff_channel_id_t ids[2] = { DSDIFF_CHAN_C, (dsdiff_channel_id_t)123 };
    static const dsdiff_channel_id_t swapped[2] = { DSDIFF_CHAN_SRGT, DSDIFF_CHAN_SLFT };
    static const dsdiff_channel_id_t invalid[2] = { DSDIFF_CHAN_C, DSDIFF_CHAN_INVALID };
    static const uint8_t data[] = "0123456789";
    dsdiff_channel_id_t ids_out[2];
    dsdiff_t *file = NULL;
    uint32_t bytes_written;

    assert_int_equal(dsdiff_new(&file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_create(file, "test_write_custom_chan.dff", DSDIFF_AUDIO_DSD,
                                   2, 1, DSDIFF_SAMPLE_FREQ_64FS), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_write_dsd_data(file, data, 10, &bytes_written), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_set_channel_ids(file, ids, 2), DSDIFF_SUCCESS);

    /* Refused ids leave the previous ones in place */
    assert_int_equal(dsdiff_set_channel_ids(file, swapped, 2), DSDIFF_ERROR_INVALID_CHANNELS);
    assert_int_equal(dsdiff_set_channel_ids(file, invalid, 2), DSDIFF_ERROR_INVALID_CHANNELS);
    assert_int_equal(dsdiff_set_channel_ids(file, ids, 1), DSDIFF_ERROR_INVALID_CHANNELS);
    assert_int_equal(dsdiff_finalize(file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_close(file), DSDIFF_SUCCESS);

    assert_file_audio("test_write_custom_chan.dff", data, 10);
    assert_int_equal(dsdiff_new(&file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_open(file, "test_write_custom_chan.dff"), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_get_channel_ids(file, ids_out), DSDIFF_SUCCESS);
    assert_int_equal(ids_out[0], DSDIFF_CHAN_C);
    assert_int_equal(ids_out[1], 123);
    dsdiff_close(file);
}

/* =============================================================================
 * Test: Loudspeaker Configuration Set While Writing
 * ===========================================================================*/

static void test_write_loudspeaker_config(void **state)
{
    (void)state;
    static const struct { int set; dsdiff_loudspeaker_config_t expected; } cases[] = {
        { 1, DSDIFF_LS_CONFIG_MULTI6 },
        { 0, DSDIFF_LS_CONFIG_INVALID },
    };

    for (size_t i = 0; i < 2; i++) {
        dsdiff_t *file = NULL;
        dsdiff_loudspeaker_config_t config;
        uint32_t bytes_written;

        assert_int_equal(dsdiff_new(&file), DSDIFF_SUCCESS);
        assert_int_equal(dsdiff_create(file, "test_write_ls.dff", DSDIFF_AUDIO_DSD,
                                       6, 1, DSDIFF_SAMPLE_FREQ_64FS), DSDIFF_SUCCESS);
        assert_int_equal(dsdiff_write_dsd_data(file, (const uint8_t *)"123456", 6, &bytes_written),
                         DSDIFF_SUCCESS);
        if (cases[i].set) {
            assert_int_equal(dsdiff_set_loudspeaker_config(file, cases[i].expected), DSDIFF_SUCCESS);
        }
        assert_int_equal(dsdiff_finalize(file), DSDIFF_SUCCESS);
        assert_int_equal(dsdiff_close(file), DSDIFF_SUCCESS);

        assert_int_equal(dsdiff_new(&file), DSDIFF_SUCCESS);
        assert_int_equal(dsdiff_open(file, "test_write_ls.dff"), DSDIFF_SUCCESS);
        assert_int_equal(dsdiff_get_loudspeaker_config(file, &config), DSDIFF_SUCCESS);
        assert_int_equal(config, cases[i].expected);
        dsdiff_close(file);
    }
}

/* =============================================================================
 * Test: Seeking Back and Writing After Finalize
 * ===========================================================================*/

static void test_write_after_seek_and_finalize(void **state)
{
    (void)state;
    dsdiff_t *file = NULL;
    uint32_t bytes_written;
    uint64_t size;

    assert_int_equal(dsdiff_new(&file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_create(file, "test_write_append.dff", DSDIFF_AUDIO_DSD,
                                   1, 1, DSDIFF_SAMPLE_FREQ_64FS), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_write_dsd_data(file, (const uint8_t *)"01234", 5, &bytes_written),
                     DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_set_disc_title(file, "Title"), DSDIFF_SUCCESS);

    /* Overwriting is not appending */
    assert_int_equal(dsdiff_seek_dsd_data(file, 1, DSDIFF_SEEK_SET), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_write_dsd_data(file, (const uint8_t *)"AB", 2, &bytes_written),
                     DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_get_dsd_data_size(file, &size), DSDIFF_SUCCESS);
    assert_int_equal(size, 5);

    /* There is an odd number of bytes, so a pad byte follows them now */
    assert_int_equal(dsdiff_finalize(file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_write_dsd_data(file, (const uint8_t *)"5678", 4, &bytes_written),
                     DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_finalize(file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_finalize(file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_close(file), DSDIFF_SUCCESS);

    assert_file_audio("test_write_append.dff", (const uint8_t *)"0AB345678", 9);
}

/* =============================================================================
 * Test: Write with Different Sample Frequencies
 * ===========================================================================*/

static void test_write_different_sample_rate(void **state)
{
    (void)state;
    dsdiff_t *file = NULL;
    dsdiff_timecode_t timecode;
    unsigned char *data;
    unsigned long datasize = 10;
    uint32_t frames_written;
    int ret;

    ret = dsdiff_new(&file);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    memset(&timecode, 0, sizeof(timecode));
    timecode.hours = 1;
    timecode.minutes = 1;
    timecode.seconds = 1;
    timecode.samples = 1;
    dsdiff_set_start_timecode(file, &timecode);

    /* Create DSD file with 128FS sample rate */
    ret = dsdiff_create(file, "test_write_128fs.dff", DSDIFF_AUDIO_DSD,
                        2, 1, DSDIFF_SAMPLE_FREQ_128FS);
    assert_int_equal(ret, DSDIFF_SUCCESS);

    /* Write data */
    data = (unsigned char*)sa_malloc(2 * datasize);
    memset(data, 1, 2 * datasize);
    ret = dsdiff_write_dsd_data(file, data, datasize, &frames_written);
    assert_int_equal(ret, DSDIFF_SUCCESS);
    sa_free(data);

    assert_int_equal(dsdiff_finalize(file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_close(file), DSDIFF_SUCCESS);
}

/* =============================================================================
 * Main Test Runner
 * ===========================================================================*/

int main(void)
{
    const struct CMUnitTest basic_write_tests[] = {
        cmocka_unit_test(test_write_basic_mono),
        cmocka_unit_test(test_write_basic_stereo),
    };

    const struct CMUnitTest sector_buffering_tests[] = {
        cmocka_unit_test(test_write_sector_buffered),
    };

    const struct CMUnitTest large_file_tests[] = {
        cmocka_unit_test(test_write_1mb),
    };

    const struct CMUnitTest error_handling_tests[] = {
        cmocka_unit_test(test_write_invalid_timecode),
    };

    const struct CMUnitTest advanced_tests[] = {
        cmocka_unit_test(test_write_custom_channel_ids),
        cmocka_unit_test(test_write_loudspeaker_config),
        cmocka_unit_test(test_write_after_seek_and_finalize),
        cmocka_unit_test(test_write_different_sample_rate),
    };

    int failed = 0;

    failed += cmocka_run_group_tests_name("Basic Write Tests",
                                          basic_write_tests, group_setup, NULL);
    failed += cmocka_run_group_tests_name("Sector Buffering Tests",
                                          sector_buffering_tests, NULL, NULL);
    failed += cmocka_run_group_tests_name("Large File Tests",
                                          large_file_tests, NULL, NULL);
    failed += cmocka_run_group_tests_name("Error Handling Tests",
                                          error_handling_tests, NULL, NULL);
    failed += cmocka_run_group_tests_name("Advanced Tests",
                                          advanced_tests, NULL, group_teardown);

    return failed;
}
