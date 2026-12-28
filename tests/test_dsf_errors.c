/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief DSF files and call sequences that must fail cleanly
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

#include <libdsf/dsf.h>

#include <libsautil/compat.h>
#include <libsautil/mem.h>

#include <limits.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <cmocka.h>

#ifndef _WIN32
#include <signal.h>
#include <sys/resource.h>
#endif

#define TEST_FILE "errors.dsf"

#define CHANNELS    2
#define GROUP       (CHANNELS * DSF_BLOCK_SIZE_PER_CHANNEL)
#define AUDIO_START 92

/* Offsets of the header fields the tests damage */
#define OFF_DSD_SIZE     4
#define OFF_FILE_SIZE    12
#define OFF_METADATA     20
#define OFF_FMT_ID       28
#define OFF_FMT_SIZE     32
#define OFF_VERSION      40
#define OFF_CHANNELS     52
#define OFF_SAMPLE_RATE  56
#define OFF_BITS         60
#define OFF_SAMPLE_COUNT 64
#define OFF_BLOCK_SIZE   72
#define OFF_DATA_ID      80
#define OFF_DATA_SIZE    84

static const uint8_t TAG[] = "ID3 a tag of some length";
static const uint8_t LONG_TAG[] = "ID3 another tag, which is quite a bit longer than the first";

typedef struct {
    uint8_t data[AUDIO_START + 3 * GROUP + 64];
    size_t size;
} image_t;

/* Differs between channels, blocks and block groups */
static uint8_t pattern(size_t i)
{
    return (uint8_t)(i * 31 + i / 251);
}

static void fill_pattern(uint8_t *buffer, size_t offset, size_t size)
{
    for (size_t i = 0; i < size; i++) {
        buffer[i] = pattern(offset + i);
    }
}

static dsf_t *new_handle(void)
{
    dsf_t *handle = NULL;
    assert_int_equal(dsf_alloc(&handle), DSF_SUCCESS);
    return handle;
}

static void close_handle(dsf_t *handle)
{
    assert_int_equal(dsf_close(handle), DSF_SUCCESS);
    assert_int_equal(dsf_free(handle), DSF_SUCCESS);
}

static dsf_t *create_file(void)
{
    dsf_t *handle = new_handle();
    assert_int_equal(dsf_create(handle, TEST_FILE, DSF_SAMPLE_FREQ_64FS, DSF_CHANNEL_TYPE_STEREO,
                                CHANNELS, DSF_BITS_PER_SAMPLE_1), DSF_SUCCESS);
    return handle;
}

static void write_pattern(dsf_t *handle, size_t offset, size_t size)
{
    static uint8_t buffer[4 * GROUP];
    size_t written;

    assert_true(size <= sizeof(buffer));
    fill_pattern(buffer, offset, size);
    assert_int_equal(dsf_write_audio_data(handle, buffer, size, &written), DSF_SUCCESS);
}

/* A finished file with `size` bytes of the pattern and, unless tag is NULL, metadata */
static void make_file(size_t size, const uint8_t *tag, size_t tag_size)
{
    dsf_t *handle = create_file();

    write_pattern(handle, 0, size);
    if (tag) {
        assert_int_equal(dsf_write_metadata(handle, tag, tag_size), DSF_SUCCESS);
    }
    assert_int_equal(dsf_finalize(handle), DSF_SUCCESS);
    close_handle(handle);
}

static void load_image(image_t *image)
{
    FILE *file = fopen(TEST_FILE, "rb");
    assert_non_null(file);
    image->size = fread(image->data, 1, sizeof(image->data), file);
    fclose(file);
}

static void store_image(const image_t *image)
{
    FILE *file = fopen(TEST_FILE, "wb");
    assert_non_null(file);
    assert_int_equal(fwrite(image->data, 1, image->size, file), image->size);
    assert_int_equal(fclose(file), 0);
}

static void put_le(image_t *image, size_t offset, uint64_t value, int width)
{
    for (int i = 0; i < width; i++) {
        image->data[offset + i] = (uint8_t)(value >> (8 * i));
    }
}

/* Reads to the end in odd steps and expects exactly the first `size` bytes of the pattern */
static void check_audio(dsf_t *handle, size_t size)
{
    uint8_t buffer[1000];
    size_t total = 0;
    size_t got;
    int ret;

    while ((ret = dsf_read_audio_data(handle, buffer, sizeof(buffer), &got)) == DSF_SUCCESS) {
        assert_true(got > 0 && got <= size - total);
        for (size_t i = 0; i < got; i++) {
            assert_int_equal(buffer[i], pattern(total + i));
        }
        total += got;
    }
    assert_int_equal(ret, DSF_ERROR_END_OF_DATA);
    assert_int_equal(got, 0);
    assert_int_equal(total, size);
}

/* Opens TEST_FILE and checks its audio, its metadata (NULL for none) and its structure */
static void check_file(size_t audio_size, const uint8_t *tag, size_t tag_size)
{
    dsf_t *handle = new_handle();
    dsf_file_info_t info;
    uint8_t *metadata = NULL;
    uint64_t metadata_size = 0;

    assert_int_equal(dsf_open(handle, TEST_FILE), DSF_SUCCESS);
    assert_int_equal(dsf_validate(handle), DSF_SUCCESS);
    assert_int_equal(dsf_get_file_info(handle, &info), DSF_SUCCESS);
    assert_int_equal(info.audio_data_size, audio_size);
    assert_int_equal(info.file_size, AUDIO_START + audio_size + tag_size);
    if (tag) {
        assert_int_equal(info.metadata_offset, AUDIO_START + audio_size);
        assert_int_equal(dsf_read_metadata(handle, &metadata, &metadata_size), DSF_SUCCESS);
        assert_int_equal(metadata_size, tag_size);
        assert_memory_equal(metadata, tag, tag_size);
        sa_free(metadata);
    } else {
        assert_int_equal(info.metadata_offset, 0);
        assert_int_equal(dsf_read_metadata(handle, &metadata, &metadata_size), DSF_ERROR_NO_METADATA);
    }
    check_audio(handle, audio_size);
    close_handle(handle);
}

static int teardown(void **state)
{
    (void)state;
    remove(TEST_FILE);
    return 0;
}

/* =============================================================================
 * Damaged files
 * ===========================================================================*/

static int open_result(void)
{
    dsf_t *handle = new_handle();
    int ret = dsf_open(handle, TEST_FILE);
    dsf_file_mode_t mode;

    if (ret != DSF_SUCCESS) {
        assert_int_equal(dsf_get_file_mode(handle, &mode), DSF_SUCCESS);
        assert_int_equal(mode, DSF_FILE_MODE_CLOSED);
    }
    assert_int_equal(dsf_free(handle), DSF_SUCCESS);
    return ret;
}

static void test_bad_header_fields_are_refused(void **state)
{
    (void)state;
    static const struct {
        size_t offset;
        uint64_t value;
        int width;
    } cases[] = {
        { 0, 0x58585858, 4 },
        { OFF_DSD_SIZE, 27, 8 },
        { OFF_DSD_SIZE, UINT64_MAX, 8 },
        { OFF_FMT_ID, 0x58585858, 4 },
        { OFF_FMT_SIZE, 51, 8 },
        { OFF_FMT_SIZE, UINT64_MAX, 8 },
        { OFF_VERSION, 2, 4 },
        { OFF_CHANNELS, 0, 4 },
        { OFF_CHANNELS, 8, 4 },
        { OFF_CHANNELS, UINT32_MAX, 4 },
        { OFF_SAMPLE_RATE, 0, 4 },
        { OFF_BITS, 0, 4 },
        { OFF_BLOCK_SIZE, 0, 4 },
        { OFF_BLOCK_SIZE, UINT32_MAX, 4 },
        { OFF_DATA_ID, 0x58585858, 4 },
        { OFF_DATA_SIZE, 0, 8 },
        { OFF_DATA_SIZE, 11, 8 },
        { OFF_DATA_SIZE, 12 + GROUP + 1, 8 },
        { OFF_DATA_SIZE, INT64_MAX, 8 },
        { OFF_DATA_SIZE, (uint64_t)INT64_MAX + 1, 8 },
        { OFF_DATA_SIZE, UINT64_MAX, 8 },
    };
    image_t good;

    make_file(GROUP, NULL, 0);
    load_image(&good);
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        image_t bad = good;
        put_le(&bad, cases[i].offset, cases[i].value, cases[i].width);
        store_image(&bad);
        if (open_result() == DSF_SUCCESS) {
            fail_msg("case %zu was accepted", i);
        }
    }
    store_image(&good);
    assert_int_equal(open_result(), DSF_SUCCESS);
}

static void test_truncated_files_are_refused(void **state)
{
    (void)state;
    image_t image;

    make_file(GROUP, NULL, 0);
    load_image(&image);
    for (size_t size = 0; size < AUDIO_START; size++) {
        image.size = size;
        store_image(&image);
        assert_int_not_equal(open_result(), DSF_SUCCESS);
    }
    image.size = AUDIO_START + GROUP - 1;
    store_image(&image);
    assert_int_not_equal(open_result(), DSF_SUCCESS);
}

static void test_metadata_pointer_outside_the_tail_is_no_metadata(void **state)
{
    (void)state;
    static const uint64_t pointers[] = {
        1, AUDIO_START, AUDIO_START + GROUP - 1, AUDIO_START + GROUP + sizeof(TAG),
        (uint64_t)INT64_MAX + 1, UINT64_MAX,
    };
    image_t good;

    make_file(GROUP, TAG, sizeof(TAG));
    load_image(&good);
    for (size_t i = 0; i < sizeof(pointers) / sizeof(pointers[0]); i++) {
        image_t bad = good;
        dsf_t *handle = new_handle();
        int has_metadata = -1;

        put_le(&bad, OFF_METADATA, pointers[i], 8);
        store_image(&bad);
        assert_int_equal(dsf_open(handle, TEST_FILE), DSF_SUCCESS);
        assert_int_equal(dsf_has_metadata(handle, &has_metadata), DSF_SUCCESS);
        assert_int_equal(has_metadata, 0);
        check_audio(handle, GROUP);
        close_handle(handle);
    }
}

/* The audio can still be read, but the caller can tell that a tag is missing */
static void test_metadata_that_cannot_be_loaded(void **state)
{
    (void)state;
    static uint8_t tag[200000];
    dsf_t *handle = new_handle();
    uint8_t *metadata = NULL;
    uint64_t size = 0;
    int has_metadata = -1;

    make_file(GROUP, tag, sizeof(tag));
    sa_max_alloc(sizeof(tag) - 1);
    int ret = dsf_open(handle, TEST_FILE);
    sa_max_alloc(INT_MAX);
    assert_int_equal(ret, DSF_SUCCESS);
    assert_int_equal(dsf_has_metadata(handle, &has_metadata), DSF_SUCCESS);
    assert_int_equal(has_metadata, 0);
    assert_int_equal(dsf_read_metadata(handle, &metadata, &size), DSF_ERROR_OUT_OF_MEMORY);
    check_audio(handle, GROUP);
    close_handle(handle);
}

static void test_sample_count_is_limited_to_the_audio_present(void **state)
{
    (void)state;
    static const uint64_t counts[] = { 0, DSF_BLOCK_SIZE_PER_CHANNEL * 8 + 1, UINT64_MAX };
    const uint64_t present = DSF_BLOCK_SIZE_PER_CHANNEL * 8;
    image_t image;

    make_file(GROUP, NULL, 0);
    load_image(&image);
    for (size_t i = 0; i < sizeof(counts) / sizeof(counts[0]); i++) {
        dsf_t *handle = new_handle();
        uint64_t count = 0;
        double duration = 0;

        put_le(&image, OFF_SAMPLE_COUNT, counts[i], 8);
        store_image(&image);
        assert_int_equal(dsf_open(handle, TEST_FILE), DSF_SUCCESS);
        assert_int_equal(dsf_get_sample_count(handle, &count), DSF_SUCCESS);
        assert_int_equal(count, present);
        assert_int_equal(dsf_get_duration(handle, &duration), DSF_SUCCESS);
        assert_true(duration == (double)present / DSF_SAMPLE_FREQ_64FS);
        close_handle(handle);
    }
}

static void test_info_has_the_fields_of_the_dsd_chunk(void **state)
{
    (void)state;
    dsf_t *handle = new_handle();
    dsf_file_info_t info;

    make_file(GROUP, TAG, sizeof(TAG));
    assert_int_equal(dsf_open(handle, TEST_FILE), DSF_SUCCESS);
    assert_int_equal(dsf_get_file_info(handle, &info), DSF_SUCCESS);
    assert_int_equal(info.file_size, AUDIO_START + GROUP + sizeof(TAG));
    assert_int_equal(info.metadata_offset, AUDIO_START + GROUP);
    close_handle(handle);
}

/* =============================================================================
 * End of the audio
 * ===========================================================================*/

static void test_reading_stops_before_the_metadata(void **state)
{
    (void)state;
    make_file(2 * GROUP, LONG_TAG, sizeof(LONG_TAG));
    check_file(2 * GROUP, LONG_TAG, sizeof(LONG_TAG));
}

static void test_short_last_block_group_is_read(void **state)
{
    (void)state;
    const size_t per_channel = 100;
    const size_t data_size = GROUP + DSF_BLOCK_SIZE_PER_CHANNEL + per_channel;
    dsf_t *handle = new_handle();
    image_t image;

    make_file(2 * GROUP, NULL, 0);
    load_image(&image);
    image.size = AUDIO_START + data_size;
    put_le(&image, OFF_FILE_SIZE, image.size, 8);
    put_le(&image, OFF_DATA_SIZE, 12 + data_size, 8);
    store_image(&image);

    assert_int_equal(dsf_open(handle, TEST_FILE), DSF_SUCCESS);
    check_audio(handle, GROUP + CHANNELS * per_channel);
    close_handle(handle);
}

static void test_seek_uses_offsets_in_the_returned_data(void **state)
{
    (void)state;
    const int64_t size = 3 * GROUP;
    static const struct {
        int64_t offset;
        dsf_seek_dir_t origin;
        int64_t expected;
    } steps[] = {
        { 1, DSF_SEEK_SET, 1 },
        { GROUP + 4097, DSF_SEEK_SET, GROUP + 4097 },
        { 3, DSF_SEEK_CUR, GROUP + 4097 + 10 + 3 },
        { -GROUP, DSF_SEEK_CUR, 4097 + 10 + 3 + 10 },
        { -1, DSF_SEEK_END, 3 * GROUP - 1 },
        { 0, DSF_SEEK_END, 3 * GROUP },
        { 5, DSF_SEEK_END, 3 * GROUP },
        { INT64_MAX, DSF_SEEK_CUR, 3 * GROUP },
        { INT64_MIN, DSF_SEEK_CUR, 0 },
        { INT64_MIN, DSF_SEEK_END, 0 },
        { -1, DSF_SEEK_SET, 0 },
    };
    dsf_t *handle = new_handle();

    make_file((size_t)size, TAG, sizeof(TAG));
    assert_int_equal(dsf_open(handle, TEST_FILE), DSF_SUCCESS);
    for (size_t i = 0; i < sizeof(steps) / sizeof(steps[0]); i++) {
        const int64_t at = steps[i].expected;
        const size_t want = size - at < 10 ? (size_t)(size - at) : 10;
        uint8_t buffer[10];
        uint64_t position = 0;
        size_t got = 0;

        assert_int_equal(dsf_seek_audio_data(handle, steps[i].offset, steps[i].origin), DSF_SUCCESS);
        assert_int_equal(dsf_get_audio_position(handle, &position), DSF_SUCCESS);
        assert_int_equal(position, at);
        assert_int_equal(dsf_read_audio_data(handle, buffer, sizeof(buffer), &got),
                         want ? DSF_SUCCESS : DSF_ERROR_END_OF_DATA);
        assert_int_equal(got, want);
        for (size_t k = 0; k < got; k++) {
            assert_int_equal(buffer[k], pattern((size_t)at + k));
        }
        assert_int_equal(dsf_get_audio_position(handle, &position), DSF_SUCCESS);
        assert_int_equal(position, at + (int64_t)want);
    }
    close_handle(handle);
}

static void test_validate_keeps_the_read_position(void **state)
{
    (void)state;
    static uint8_t buffer[GROUP];
    dsf_t *handle = new_handle();
    size_t got;

    make_file(2 * GROUP, NULL, 0);
    assert_int_equal(dsf_open(handle, TEST_FILE), DSF_SUCCESS);
    for (size_t at = 0; at < 2 * GROUP; at += got) {
        assert_int_equal(dsf_read_audio_data(handle, buffer, sizeof(buffer), &got), DSF_SUCCESS);
        for (size_t i = 0; i < got; i++) {
            assert_int_equal(buffer[i], pattern(at + i));
        }
        assert_int_equal(dsf_validate(handle), DSF_SUCCESS);
    }
    close_handle(handle);
}

/* =============================================================================
 * Modify
 * ===========================================================================*/

static void modify(const uint8_t *tag, size_t tag_size, int finalize_calls, int read_first)
{
    dsf_t *handle = new_handle();

    assert_int_equal(dsf_open_modify(handle, TEST_FILE), DSF_SUCCESS);
    if (read_first) {
        uint8_t buffer[100];
        size_t got;
        assert_int_equal(dsf_read_audio_data(handle, buffer, sizeof(buffer), &got), DSF_SUCCESS);
    }
    if (tag) {
        assert_int_equal(dsf_write_metadata(handle, tag, tag_size), DSF_SUCCESS);
    }
    for (int i = 0; i < finalize_calls; i++) {
        assert_int_equal(dsf_finalize(handle), DSF_SUCCESS);
    }
    close_handle(handle);
}

static void test_modify_keeps_the_audio(void **state)
{
    (void)state;
    for (int read_first = 0; read_first < 2; read_first++) {
        make_file(2 * GROUP, NULL, 0);
        modify(LONG_TAG, sizeof(LONG_TAG), 1, read_first);
        check_file(2 * GROUP, LONG_TAG, sizeof(LONG_TAG));
        modify(TAG, sizeof(TAG), 1, read_first);
        check_file(2 * GROUP, TAG, sizeof(TAG));
        modify(NULL, 0, 1, read_first);
        check_file(2 * GROUP, TAG, sizeof(TAG));
    }
}

static void test_modify_keeps_the_sample_count(void **state)
{
    (void)state;
    dsf_t *handle = new_handle();
    uint64_t count = 0;

    make_file(GROUP + 100 * CHANNELS, NULL, 0);
    modify(TAG, sizeof(TAG), 1, 0);
    assert_int_equal(dsf_open(handle, TEST_FILE), DSF_SUCCESS);
    assert_int_equal(dsf_get_sample_count(handle, &count), DSF_SUCCESS);
    assert_int_equal(count, (DSF_BLOCK_SIZE_PER_CHANNEL + 100) * 8);
    close_handle(handle);
}

static void test_closing_without_finalize_changes_nothing(void **state)
{
    (void)state;
    static image_t before, after;

    make_file(2 * GROUP, TAG, sizeof(TAG));
    load_image(&before);
    modify(LONG_TAG, sizeof(LONG_TAG), 0, 1);
    load_image(&after);
    assert_int_equal(after.size, before.size);
    assert_memory_equal(after.data, before.data, before.size);
}

static void test_reading_continues_after_finalize(void **state)
{
    (void)state;
    static uint8_t buffer[GROUP + 10];
    dsf_t *handle = new_handle();
    size_t got = 0;

    make_file(3 * GROUP, NULL, 0);
    assert_int_equal(dsf_open_modify(handle, TEST_FILE), DSF_SUCCESS);
    assert_int_equal(dsf_read_audio_data(handle, buffer, sizeof(buffer), &got), DSF_SUCCESS);
    assert_int_equal(dsf_write_metadata(handle, TAG, sizeof(TAG)), DSF_SUCCESS);
    assert_int_equal(dsf_finalize(handle), DSF_SUCCESS);
    for (size_t at = sizeof(buffer); at < 3 * GROUP; at += got) {
        assert_int_equal(dsf_read_audio_data(handle, buffer, sizeof(buffer), &got), DSF_SUCCESS);
        for (size_t i = 0; i < got; i++) {
            assert_int_equal(buffer[i], pattern(at + i));
        }
    }
    close_handle(handle);
}

/* =============================================================================
 * Call sequences
 * ===========================================================================*/

static void test_finalize_can_be_repeated(void **state)
{
    (void)state;
    dsf_t *handle = create_file();

    write_pattern(handle, 0, GROUP);
    assert_int_equal(dsf_write_metadata(handle, LONG_TAG, sizeof(LONG_TAG)), DSF_SUCCESS);
    assert_int_equal(dsf_finalize(handle), DSF_SUCCESS);
    assert_int_equal(dsf_finalize(handle), DSF_SUCCESS);
    write_pattern(handle, GROUP, GROUP);
    assert_int_equal(dsf_write_metadata(handle, TAG, sizeof(TAG)), DSF_SUCCESS);
    assert_int_equal(dsf_finalize(handle), DSF_SUCCESS);
    close_handle(handle);
    check_file(2 * GROUP, TAG, sizeof(TAG));

    modify(LONG_TAG, sizeof(LONG_TAG), 2, 0);
    check_file(2 * GROUP, LONG_TAG, sizeof(LONG_TAG));
}

static void test_no_audio_after_the_padding(void **state)
{
    (void)state;
    static const uint8_t more[CHANNELS] = { 1, 2 };
    dsf_t *handle = create_file();
    size_t written;

    write_pattern(handle, 0, 100 * CHANNELS);
    assert_int_equal(dsf_flush_audio_data(handle), DSF_SUCCESS);
    assert_int_equal(dsf_write_audio_data(handle, more, sizeof(more), &written),
                     DSF_ERROR_OPERATION_NOT_ALLOWED);
    assert_int_equal(dsf_finalize(handle), DSF_SUCCESS);
    close_handle(handle);
}

static void test_failed_open_leaves_a_usable_handle(void **state)
{
    (void)state;
    dsf_t *handle = new_handle();
    image_t image;

    make_file(GROUP, TAG, sizeof(TAG));
    load_image(&image);
    put_le(&image, OFF_DATA_SIZE, UINT64_MAX, 8);
    store_image(&image);
    assert_int_not_equal(dsf_open(handle, TEST_FILE), DSF_SUCCESS);
    assert_int_not_equal(dsf_open_modify(handle, TEST_FILE), DSF_SUCCESS);
    assert_int_equal(dsf_open(handle, "no-such-directory/file.dsf"), DSF_ERROR_FILE_NOT_FOUND);
    assert_int_equal(dsf_create(handle, "no-such-directory/file.dsf", DSF_SAMPLE_FREQ_64FS,
                                DSF_CHANNEL_TYPE_STEREO, CHANNELS, DSF_BITS_PER_SAMPLE_1),
                     DSF_ERROR_CANNOT_CREATE_FILE);
    assert_int_equal(dsf_close(handle), DSF_SUCCESS);

    make_file(GROUP, NULL, 0);
    assert_int_equal(dsf_open(handle, TEST_FILE), DSF_SUCCESS);
    check_audio(handle, GROUP);
    close_handle(handle);
}

static void test_open_handle_is_not_reused(void **state)
{
    (void)state;
    dsf_t *handle = new_handle();

    make_file(GROUP, NULL, 0);
    assert_int_equal(dsf_open(handle, TEST_FILE), DSF_SUCCESS);
    assert_int_equal(dsf_open(handle, TEST_FILE), DSF_ERROR_ALREADY_OPEN);
    assert_int_equal(dsf_open_modify(handle, TEST_FILE), DSF_ERROR_ALREADY_OPEN);
    assert_int_equal(dsf_create(handle, TEST_FILE, DSF_SAMPLE_FREQ_64FS, DSF_CHANNEL_TYPE_STEREO,
                                CHANNELS, DSF_BITS_PER_SAMPLE_1), DSF_ERROR_ALREADY_OPEN);
    check_audio(handle, GROUP);
    close_handle(handle);
}

static void test_free_closes_an_open_handle(void **state)
{
    (void)state;
    dsf_t *handle = new_handle();

    make_file(GROUP, TAG, sizeof(TAG));
    assert_int_equal(dsf_open(handle, TEST_FILE), DSF_SUCCESS);
    assert_int_equal(dsf_free(handle), DSF_SUCCESS);
}

static void test_calls_in_the_wrong_mode(void **state)
{
    (void)state;
    uint8_t buffer[CHANNELS] = { 0 };
    dsf_t *handle = create_file();
    size_t count;

    assert_int_equal(dsf_read_audio_data(handle, buffer, sizeof(buffer), &count),
                     DSF_ERROR_INVALID_MODE);
    assert_int_equal(dsf_seek_to_audio_start(handle), DSF_ERROR_INVALID_MODE);
    assert_int_equal(dsf_validate(handle), DSF_ERROR_INVALID_MODE);
    assert_int_equal(dsf_write_audio_data(handle, buffer, 1, &count), DSF_ERROR_INVALID_PARAMETER);
    assert_int_equal(dsf_finalize(handle), DSF_SUCCESS);
    assert_int_equal(dsf_close(handle), DSF_SUCCESS);
    assert_int_equal(dsf_finalize(handle), DSF_ERROR_INVALID_MODE);

    assert_int_equal(dsf_open_modify(handle, TEST_FILE), DSF_SUCCESS);
    assert_int_equal(dsf_write_audio_data(handle, buffer, sizeof(buffer), &count),
                     DSF_ERROR_INVALID_MODE);
    assert_int_equal(dsf_close(handle), DSF_SUCCESS);

    assert_int_equal(dsf_open(handle, TEST_FILE), DSF_SUCCESS);
    assert_int_equal(dsf_write_metadata(handle, TAG, sizeof(TAG)), DSF_ERROR_INVALID_MODE);
    assert_int_equal(dsf_finalize(handle), DSF_ERROR_INVALID_MODE);
    close_handle(handle);
}

#ifndef _WIN32
/* A file size limit stands in for a full disk */
static void limit_file_size(rlim_t size, struct rlimit *old_limit)
{
    struct rlimit limit;

    signal(SIGXFSZ, SIG_IGN);
    assert_int_equal(getrlimit(RLIMIT_FSIZE, old_limit), 0);
    limit = *old_limit;
    limit.rlim_cur = size;
    assert_int_equal(setrlimit(RLIMIT_FSIZE, &limit), 0);
}

static void restore_file_size(const struct rlimit *old_limit)
{
    setrlimit(RLIMIT_FSIZE, old_limit);
    signal(SIGXFSZ, SIG_DFL);
}

static void test_writes_after_a_failed_write(void **state)
{
    (void)state;
    static uint8_t buffer[GROUP];
    dsf_t *handle = create_file();
    struct rlimit old_limit;
    size_t written;
    int first = DSF_SUCCESS;
    int later = DSF_SUCCESS;
    int finalized;

    limit_file_size(3 * GROUP, &old_limit);
    for (int i = 0; i < 16 && first == DSF_SUCCESS; i++) {
        first = dsf_write_audio_data(handle, buffer, sizeof(buffer), &written);
    }
    for (int i = 0; i < 4; i++) {
        later = dsf_write_audio_data(handle, buffer, sizeof(buffer), &written);
    }
    restore_file_size(&old_limit);
    finalized = dsf_finalize(handle);

    dsf_free(handle);
    assert_int_equal(first, DSF_ERROR_WRITE);
    assert_int_equal(later, DSF_ERROR_WRITE);
    assert_int_equal(finalized, DSF_ERROR_WRITE);
}

static void test_finalize_reports_a_full_disk(void **state)
{
    (void)state;
    static uint8_t tag[3 * GROUP];
    dsf_t *handle = create_file();
    struct rlimit old_limit;
    size_t written;
    int later;
    int ret;

    write_pattern(handle, 0, GROUP);
    assert_int_equal(dsf_write_metadata(handle, tag, sizeof(tag)), DSF_SUCCESS);
    limit_file_size(2 * GROUP, &old_limit);
    ret = dsf_finalize(handle);
    restore_file_size(&old_limit);
    later = dsf_write_audio_data(handle, tag, CHANNELS, &written);
    dsf_free(handle);
    assert_int_equal(ret, DSF_ERROR_WRITE);
    assert_int_equal(later, DSF_ERROR_WRITE);
}
#endif

int main(void)
{
    const struct CMUnitTest tests[] = {
        cmocka_unit_test(test_bad_header_fields_are_refused),
        cmocka_unit_test(test_truncated_files_are_refused),
        cmocka_unit_test(test_metadata_pointer_outside_the_tail_is_no_metadata),
        cmocka_unit_test(test_metadata_that_cannot_be_loaded),
        cmocka_unit_test(test_sample_count_is_limited_to_the_audio_present),
        cmocka_unit_test(test_info_has_the_fields_of_the_dsd_chunk),
        cmocka_unit_test(test_reading_stops_before_the_metadata),
        cmocka_unit_test(test_short_last_block_group_is_read),
        cmocka_unit_test(test_seek_uses_offsets_in_the_returned_data),
        cmocka_unit_test(test_validate_keeps_the_read_position),
        cmocka_unit_test(test_modify_keeps_the_audio),
        cmocka_unit_test(test_modify_keeps_the_sample_count),
        cmocka_unit_test(test_closing_without_finalize_changes_nothing),
        cmocka_unit_test(test_reading_continues_after_finalize),
        cmocka_unit_test(test_finalize_can_be_repeated),
        cmocka_unit_test(test_no_audio_after_the_padding),
        cmocka_unit_test(test_failed_open_leaves_a_usable_handle),
        cmocka_unit_test(test_open_handle_is_not_reused),
        cmocka_unit_test(test_free_closes_an_open_handle),
        cmocka_unit_test(test_calls_in_the_wrong_mode),
#ifndef _WIN32
        cmocka_unit_test(test_writes_after_a_failed_write),
        cmocka_unit_test(test_finalize_reports_a_full_disk),
#endif
    };

    return cmocka_run_group_tests(tests, NULL, teardown);
}
