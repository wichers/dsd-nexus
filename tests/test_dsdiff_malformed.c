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

/* Damaged and unusual DSDIFF files: the reader must return an error or the right data */

#include <stdarg.h>
#include <stddef.h>
#include <setjmp.h>
#include <cmocka.h>

#include <libdsdiff/dsdiff.h>

#include "dff_builder.h"
#include "dsdiff_types.h"

#include <libsautil/mem.h>

#define TEST_FILE "malformed.dff"

static dff_blob_t blob;

static int open_blob(dsdiff_t **file)
{
    dff_save(&blob, TEST_FILE);
    assert_int_equal(dsdiff_new(file), DSDIFF_SUCCESS);
    return dsdiff_open(*file, TEST_FILE);
}

static void assert_blob_opens(void)
{
    dsdiff_t *file = NULL;
    assert_int_equal(open_blob(&file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_close(file), DSDIFF_SUCCESS);
}

static void assert_blob_fails(int expected)
{
    dsdiff_t *file = NULL;
    assert_int_equal(open_blob(&file), expected);
    dsdiff_close(file);
}

/* =============================================================================
 * Chunk sizes
 * ===========================================================================*/

static void test_reference_file_opens(void **state)
{
    (void)state;
    size_t form = dff_begin_form(&blob);
    dff_head(&blob, "DSD ");
    dff_audio(&blob);
    dff_end(&blob, form);
    assert_blob_opens();
}

static void test_truncated_file(void **state)
{
    (void)state;
    size_t form = dff_begin_form(&blob);
    dff_head(&blob, "DSD ");
    dff_audio(&blob);
    dff_end(&blob, form);

    size_t full = blob.size;
    for (size_t size = 0; size < full; size++) {
        dsdiff_t *file = NULL;
        blob.size = size;
        assert_int_not_equal(open_blob(&file), DSDIFF_SUCCESS);
        dsdiff_close(file);
    }
}

/* Every size here reaches past the end of the parent chunk; most overflow a sum */
static const uint64_t bad_sizes[] = {
    UINT64_MAX, UINT64_MAX - 1, UINT64_MAX - 11, UINT64_MAX - 200,
    (uint64_t)INT64_MAX + 1, INT64_MAX, (uint64_t)UINT32_MAX + 1, UINT32_MAX, 10000,
};

static void test_oversized_chunks(void **state)
{
    (void)state;
    static const char *const ids[] = { "COMT", "ID3 ", "MANF", "DIIN", "DSTI", "XXXX", "DSD " };

    for (size_t i = 0; i < sizeof(ids) / sizeof(ids[0]); i++) {
        for (size_t j = 0; j < sizeof(bad_sizes) / sizeof(bad_sizes[0]); j++) {
            size_t form = dff_begin_form(&blob);
            dff_head(&blob, "DSD ");
            if (strcmp(ids[i], "DSD ") != 0) {
                dff_audio(&blob);
            }
            size_t chunk = dff_begin(&blob, ids[i]);
            dff_fill(&blob, 0, 32);
            dff_end(&blob, chunk);
            dff_end(&blob, form);
            dff_patch_size(&blob, chunk, bad_sizes[j]);
            assert_blob_fails(DSDIFF_ERROR_INVALID_CHUNK);
        }
    }
}

static void test_oversized_diin_chunks(void **state)
{
    (void)state;
    static const char *const ids[] = { "EMID", "DIAR", "DITI", "MARK", "XXXX" };

    for (size_t i = 0; i < sizeof(ids) / sizeof(ids[0]); i++) {
        for (size_t j = 0; j < sizeof(bad_sizes) / sizeof(bad_sizes[0]); j++) {
            size_t form = dff_begin_form(&blob);
            dff_head(&blob, "DSD ");
            dff_audio(&blob);
            size_t diin = dff_begin(&blob, "DIIN");
            size_t chunk = dff_begin(&blob, ids[i]);
            dff_fill(&blob, 0, 32);
            dff_end(&blob, chunk);
            dff_end(&blob, diin);
            dff_end(&blob, form);
            dff_patch_size(&blob, chunk, bad_sizes[j]);
            assert_blob_fails(DSDIFF_ERROR_INVALID_CHUNK);
        }
    }
}

/* A child chunk may not reach into its parent's siblings, even when the file is long enough */
static void test_child_larger_than_parent(void **state)
{
    (void)state;
    size_t form = dff_begin_form(&blob);
    dff_head(&blob, "DSD ");
    dff_audio(&blob);
    size_t diin = dff_begin(&blob, "DIIN");
    size_t emid = dff_begin(&blob, "EMID");
    dff_fill(&blob, 'e', 8);
    dff_end(&blob, emid);
    dff_end(&blob, diin);
    dff_chunk(&blob, "XXXX", "0123456789abcdef", 16);
    dff_end(&blob, form);
    dff_patch_size(&blob, emid, 20);
    assert_blob_fails(DSDIFF_ERROR_INVALID_CHUNK);
}

static void test_undersized_chunks(void **state)
{
    (void)state;
    static const struct { const char *id; size_t size; } top[] = {
        { "COMT", 0 }, { "COMT", 1 }, { "MANF", 0 }, { "MANF", 3 },
    };
    for (size_t i = 0; i < sizeof(top) / sizeof(top[0]); i++) {
        size_t form = dff_begin_form(&blob);
        dff_head(&blob, "DSD ");
        dff_audio(&blob);
        dff_chunk(&blob, top[i].id, "\0\0\0", top[i].size);
        dff_end(&blob, form);
        assert_blob_fails(DSDIFF_ERROR_INVALID_CHUNK);
    }

    static const struct { const char *id; size_t size; } diin[] = {
        { "DIAR", 0 }, { "DIAR", 3 }, { "DITI", 2 }, { "MARK", 0 }, { "MARK", 21 },
    };
    for (size_t i = 0; i < sizeof(diin) / sizeof(diin[0]); i++) {
        size_t form = dff_begin_form(&blob);
        dff_head(&blob, "DSD ");
        dff_audio(&blob);
        size_t parent = dff_begin(&blob, "DIIN");
        size_t chunk = dff_begin(&blob, diin[i].id);
        dff_fill(&blob, 0, diin[i].size);
        dff_end(&blob, chunk);
        dff_end(&blob, parent);
        dff_end(&blob, form);
        assert_blob_fails(DSDIFF_ERROR_INVALID_CHUNK);
    }

    for (size_t size = 0; size < 4; size++) {
        size_t form = dff_begin_form(&blob);
        dff_fver(&blob);
        dff_chunk(&blob, "PROP", "SND", size);
        dff_audio(&blob);
        dff_end(&blob, form);
        assert_blob_fails(DSDIFF_ERROR_INVALID_CHUNK);
    }
}

/* =============================================================================
 * Text lengths inside chunks
 * ===========================================================================*/

static const uint32_t bad_lengths[] = { UINT32_MAX, UINT32_MAX - 1, UINT32_MAX - 21, 0x7fffffff, 9 };

static void test_text_length_exceeds_chunk(void **state)
{
    (void)state;
    static const char *const ids[] = { "DIAR", "DITI", "MARK" };

    for (size_t i = 0; i < sizeof(ids) / sizeof(ids[0]); i++) {
        for (size_t j = 0; j < sizeof(bad_lengths) / sizeof(bad_lengths[0]); j++) {
            size_t form = dff_begin_form(&blob);
            dff_head(&blob, "DSD ");
            dff_audio(&blob);
            size_t diin = dff_begin(&blob, "DIIN");
            size_t chunk = dff_begin(&blob, ids[i]);
            if (strcmp(ids[i], "MARK") == 0) {
                dff_fill(&blob, 0, 18);
            }
            dff_be(&blob, bad_lengths[j], 4);
            dff_fill(&blob, 'x', 8);
            dff_end(&blob, chunk);
            dff_end(&blob, diin);
            dff_end(&blob, form);
            assert_blob_fails(DSDIFF_ERROR_INVALID_CHUNK);
        }
    }
}

static void test_comment_length_exceeds_chunk(void **state)
{
    (void)state;
    for (size_t j = 0; j < sizeof(bad_lengths) / sizeof(bad_lengths[0]); j++) {
        size_t form = dff_begin_form(&blob);
        dff_head(&blob, "DSD ");
        dff_audio(&blob);
        size_t comt = dff_begin(&blob, "COMT");
        dff_be(&blob, 2, 2);
        /* A good comment first, so the error path has text to release */
        dff_fill(&blob, 0, 10);
        dff_be(&blob, 2, 4);
        dff_bytes(&blob, "ok", 2);
        dff_fill(&blob, 0, 10);
        dff_be(&blob, bad_lengths[j], 4);
        dff_fill(&blob, 'x', 8);
        dff_end(&blob, comt);
        dff_end(&blob, form);
        assert_blob_fails(DSDIFF_ERROR_INVALID_CHUNK);
    }
}

static void test_comment_count_exceeds_chunk(void **state)
{
    (void)state;
    size_t form = dff_begin_form(&blob);
    dff_head(&blob, "DSD ");
    dff_audio(&blob);
    size_t comt = dff_begin(&blob, "COMT");
    dff_be(&blob, 0xffff, 2);
    dff_fill(&blob, 0, 28);
    dff_end(&blob, comt);
    dff_end(&blob, form);
    assert_blob_fails(DSDIFF_ERROR_INVALID_CHUNK);
}

/* =============================================================================
 * Required chunks and values
 * ===========================================================================*/

static void test_missing_or_repeated_property(void **state)
{
    (void)state;
    static const char *const ids[] = { "FS  ", "CHNL", "CMPR" };

    for (size_t odd_one = 0; odd_one < 3; odd_one++) {
        for (int count = 0; count <= 2; count++) {
            size_t form = dff_begin_form(&blob);
            dff_fver(&blob);
            size_t prop = dff_begin_prop(&blob);
            for (size_t i = 0; i < 3; i++) {
                for (int n = 0; n < (i == odd_one ? count : 1); n++) {
                    if (strcmp(ids[i], "FS  ") == 0) dff_fs(&blob, 2822400);
                    if (strcmp(ids[i], "CHNL") == 0) dff_chnl(&blob, "SLFT", "SRGT");
                    if (strcmp(ids[i], "CMPR") == 0) dff_cmpr(&blob, "DSD ");
                }
            }
            dff_end(&blob, prop);
            dff_audio(&blob);
            dff_end(&blob, form);
            if (count == 1) {
                assert_blob_opens();
            } else {
                assert_blob_fails(DSDIFF_ERROR_INVALID_FILE);
            }
        }
    }
}

static void test_missing_top_level_chunk(void **state)
{
    (void)state;
    size_t form;

    form = dff_begin_form(&blob);
    dff_end(&blob, form);
    assert_blob_fails(DSDIFF_ERROR_INVALID_FILE);

    form = dff_begin_form(&blob);
    dff_fver(&blob);
    dff_audio(&blob);
    dff_end(&blob, form);
    assert_blob_fails(DSDIFF_ERROR_INVALID_FILE);

    form = dff_begin_form(&blob);
    dff_head(&blob, "DSD ");
    dff_end(&blob, form);
    assert_blob_fails(DSDIFF_ERROR_INVALID_FILE);

    /* Without FVER: a PROP and audio only */
    form = dff_begin_form(&blob);
    size_t prop = dff_begin_prop(&blob);
    dff_fs(&blob, 2822400);
    dff_chnl(&blob, "SLFT", "SRGT");
    dff_cmpr(&blob, "DSD ");
    dff_end(&blob, prop);
    dff_audio(&blob);
    dff_end(&blob, form);
    assert_blob_fails(DSDIFF_ERROR_INVALID_FILE);
}

static void test_repeated_top_level_chunk(void **state)
{
    (void)state;
    size_t form;

    form = dff_begin_form(&blob);
    dff_head(&blob, "DSD ");
    dff_head(&blob, "DSD ");
    dff_audio(&blob);
    dff_end(&blob, form);
    assert_blob_fails(DSDIFF_ERROR_INVALID_FILE);

    form = dff_begin_form(&blob);
    dff_head(&blob, "DSD ");
    dff_audio(&blob);
    dff_audio(&blob);
    dff_end(&blob, form);
    assert_blob_fails(DSDIFF_ERROR_INVALID_FILE);

    form = dff_begin_form(&blob);
    dff_head(&blob, "DSD ");
    dff_audio(&blob);
    for (int i = 0; i < 2; i++) {
        size_t comt = dff_begin(&blob, "COMT");
        dff_be(&blob, 1, 2);
        dff_fill(&blob, 0, 10);
        dff_be(&blob, 4, 4);
        dff_bytes(&blob, "text", 4);
        dff_end(&blob, comt);
    }
    dff_end(&blob, form);
    assert_blob_fails(DSDIFF_ERROR_INVALID_FILE);
}

static void test_audio_type_mismatch(void **state)
{
    (void)state;
    size_t form = dff_begin_form(&blob);
    dff_head(&blob, "DST ");
    dff_audio(&blob);
    dff_end(&blob, form);
    assert_blob_fails(DSDIFF_ERROR_INVALID_FILE);
}

static void test_invalid_sample_rate(void **state)
{
    (void)state;
    static const uint32_t rates[] = { 0, 1, 74 };

    for (size_t i = 0; i < sizeof(rates) / sizeof(rates[0]); i++) {
        size_t form = dff_begin_form(&blob);
        dff_fver(&blob);
        size_t prop = dff_begin_prop(&blob);
        dff_fs(&blob, rates[i]);
        dff_chnl(&blob, "SLFT", "SRGT");
        dff_cmpr(&blob, "DSD ");
        dff_end(&blob, prop);
        dff_audio(&blob);
        dff_end(&blob, form);
        assert_blob_fails(DSDIFF_ERROR_INVALID_FILE);
    }
}

static void test_invalid_channel_count(void **state)
{
    (void)state;
    static const uint16_t counts[] = { 0, 1, 3, 0xffff };

    for (size_t i = 0; i < sizeof(counts) / sizeof(counts[0]); i++) {
        size_t form = dff_begin_form(&blob);
        dff_fver(&blob);
        size_t prop = dff_begin_prop(&blob);
        dff_fs(&blob, 2822400);
        size_t chnl = dff_begin(&blob, "CHNL");
        dff_be(&blob, counts[i], 2);
        if (counts[i] != 0) {
            dff_bytes(&blob, "SLFTSRGT", 8);
        }
        dff_end(&blob, chnl);
        dff_cmpr(&blob, "DSD ");
        dff_end(&blob, prop);
        dff_audio(&blob);
        dff_end(&blob, form);
        assert_blob_fails(DSDIFF_ERROR_INVALID_CHUNK);
    }
}

static void test_unsupported_compression(void **state)
{
    (void)state;
    size_t form = dff_begin_form(&blob);
    dff_head(&blob, "ZIP ");
    dff_audio(&blob);
    dff_end(&blob, form);
    assert_blob_fails(DSDIFF_ERROR_UNSUPPORTED_COMPRESSION);
}

/* =============================================================================
 * Files that are unusual but valid
 * ===========================================================================*/

static void test_unknown_chunks_and_missing_final_pad(void **state)
{
    (void)state;
    dsdiff_t *file = NULL;
    char title[16];
    uint32_t length = sizeof(title);

    size_t form = dff_begin_form(&blob);
    dff_head(&blob, "DSD ");
    dff_chunk(&blob, "XXXX", "odd", 3);
    dff_audio(&blob);
    dff_chunk(&blob, "YYYY", "", 0);
    size_t diin = dff_begin(&blob, "DIIN");
    dff_chunk(&blob, "ZZZZ", "odd", 3);
    size_t diti = dff_begin(&blob, "DITI");
    dff_be(&blob, 5, 4);
    dff_bytes(&blob, "Title", 5);
    dff_patch_size(&blob, diti, 9);
    dff_patch_size(&blob, diin, blob.size - diin - 12);
    dff_patch_size(&blob, form, blob.size - form - 12);

    assert_int_equal(open_blob(&file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_get_disc_title(file, &length, title), DSDIFF_SUCCESS);
    assert_string_equal(title, "Title");
    assert_int_equal(dsdiff_close(file), DSDIFF_SUCCESS);
}

static void test_bytes_after_the_form_are_ignored(void **state)
{
    (void)state;
    size_t form = dff_begin_form(&blob);
    dff_head(&blob, "DSD ");
    dff_audio(&blob);
    dff_end(&blob, form);
    dff_fill(&blob, 0xff, 100);
    assert_blob_opens();
}

static void test_generic_channel_ids(void **state)
{
    (void)state;
    dsdiff_t *file = NULL;
    dsdiff_channel_id_t ids[2];

    size_t form = dff_begin_form(&blob);
    dff_fver(&blob);
    size_t prop = dff_begin_prop(&blob);
    dff_fs(&blob, 2822400);
    dff_chnl(&blob, "C005", "C789");
    dff_cmpr(&blob, "DSD ");
    dff_end(&blob, prop);
    dff_audio(&blob);
    dff_end(&blob, form);

    assert_int_equal(open_blob(&file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_get_channel_ids(file, ids), DSDIFF_SUCCESS);
    assert_int_equal(ids[0], 5);
    assert_int_equal(ids[1], 789);
    assert_int_equal(dsdiff_close(file), DSDIFF_SUCCESS);
}

/* Repeated optional metadata is not worth refusing a file for, but must not leak */
static void test_repeated_metadata_keeps_the_last(void **state)
{
    (void)state;
    dsdiff_t *file = NULL;
    dsdiff_manufacturer_t manf;
    char text[16];
    uint32_t length;

    size_t form = dff_begin_form(&blob);
    dff_head(&blob, "DSD ");
    dff_audio(&blob);
    size_t diin = dff_begin(&blob, "DIIN");
    dff_chunk(&blob, "EMID", "first", 5);
    dff_chunk(&blob, "EMID", "last", 4);
    dff_chunk(&blob, "DIAR", "\0\0\0\x05" "first", 9);
    dff_chunk(&blob, "DIAR", "\0\0\0\x04" "last", 8);
    dff_chunk(&blob, "DITI", "\0\0\0\x05" "first", 9);
    dff_chunk(&blob, "DITI", "\0\0\0\x04" "last", 8);
    dff_end(&blob, diin);
    dff_chunk(&blob, "MANF", "ABCDfirst", 9);
    dff_chunk(&blob, "MANF", "EFGHlast", 8);
    dff_end(&blob, form);

    assert_int_equal(open_blob(&file), DSDIFF_SUCCESS);
    length = sizeof(text);
    assert_int_equal(dsdiff_get_emid(file, &length, text), DSDIFF_SUCCESS);
    assert_string_equal(text, "last");
    length = sizeof(text);
    assert_int_equal(dsdiff_get_disc_artist(file, &length, text), DSDIFF_SUCCESS);
    assert_string_equal(text, "last");
    length = sizeof(text);
    assert_int_equal(dsdiff_get_disc_title(file, &length, text), DSDIFF_SUCCESS);
    assert_string_equal(text, "last");
    assert_int_equal(dsdiff_get_manufacturer(file, &manf), DSDIFF_SUCCESS);
    assert_int_equal(manf.data_size, 4);
    assert_memory_equal(manf.data, "last", 4);
    assert_int_equal(dsdiff_close(file), DSDIFF_SUCCESS);
}

/* =============================================================================
 * DST frames
 * ===========================================================================*/

#define FRAMES 4

static size_t frame_size(int frame)
{
    return 100 + (size_t)frame * 3;
}

typedef struct {
    size_t dst;
    size_t dsti;
    size_t frames[FRAMES];
} dst_layout_t;

/* FRAMES frames, each filled with its number + 1, then DSTI and a DIIN title */
static dst_layout_t build_dst(int with_crc)
{
    dst_layout_t layout;
    size_t form = dff_begin_form(&blob);
    dff_head(&blob, "DST ");
    layout.dst = dff_begin(&blob, "DST ");
    dff_frte(&blob, FRAMES, 75);
    for (int i = 0; i < FRAMES; i++) {
        layout.frames[i] = dff_dstf(&blob, (uint8_t)(i + 1), frame_size(i));
        if (with_crc) {
            size_t crc = dff_begin(&blob, "DSTC");
            dff_fill(&blob, (uint8_t)(0xc0 + i), 4);
            dff_end(&blob, crc);
        }
    }
    dff_end(&blob, layout.dst);

    layout.dsti = dff_begin(&blob, "DSTI");
    for (int i = 0; i < FRAMES; i++) {
        dff_be(&blob, layout.frames[i], 8);
        dff_be(&blob, frame_size(i), 4);
    }
    dff_end(&blob, layout.dsti);

    size_t diin = dff_begin(&blob, "DIIN");
    dff_chunk(&blob, "DITI", "\0\0\0\x04" "Last", 8);
    dff_end(&blob, diin);
    dff_end(&blob, form);
    return layout;
}

static void assert_frame(const uint8_t *data, uint32_t size, int frame)
{
    assert_int_equal(size, frame_size(frame));
    for (uint32_t i = 0; i < size; i++) {
        assert_int_equal(data[i], frame + 1);
    }
}

static void test_dst_sequential_read_and_end(void **state)
{
    (void)state;
    uint8_t data[256];
    uint32_t size;

    for (int with_crc = 0; with_crc <= 1; with_crc++) {
        dsdiff_t *file = NULL;
        build_dst(with_crc);
        assert_int_equal(open_blob(&file), DSDIFF_SUCCESS);

        for (int pass = 0; pass < 2; pass++) {
            for (int i = 0; i < FRAMES; i++) {
                assert_int_equal(dsdiff_read_dst_frame(file, data, sizeof(data), &size), DSDIFF_SUCCESS);
                assert_frame(data, size, i);
            }
            for (int i = 0; i < 2; i++) {
                assert_int_equal(dsdiff_read_dst_frame(file, data, sizeof(data), &size),
                                 DSDIFF_ERROR_END_OF_DATA);
                assert_int_equal(size, 0);
            }
            assert_int_equal(dsdiff_seek_dsd_start(file), DSDIFF_SUCCESS);
        }
        assert_int_equal(dsdiff_close(file), DSDIFF_SUCCESS);
    }
}

static void test_chunks_after_dst_audio(void **state)
{
    (void)state;
    dsdiff_t *file = NULL;
    uint8_t data[256];
    uint32_t size, length;
    char title[16];
    int has_index = 0;

    build_dst(0);
    assert_int_equal(open_blob(&file), DSDIFF_SUCCESS);

    length = sizeof(title);
    assert_int_equal(dsdiff_get_disc_title(file, &length, title), DSDIFF_SUCCESS);
    assert_string_equal(title, "Last");
    assert_int_equal(dsdiff_has_dst_index(file, &has_index), DSDIFF_SUCCESS);
    assert_int_equal(has_index, 1);

    for (int i = FRAMES - 1; i >= 0; i--) {
        assert_int_equal(dsdiff_get_dst_frame_size(file, (uint32_t)i, &size), DSDIFF_SUCCESS);
        assert_int_equal(size, frame_size(i));
        assert_int_equal(dsdiff_read_dst_frame_at_index(file, (uint32_t)i, data, sizeof(data), &size),
                         DSDIFF_SUCCESS);
        assert_frame(data, size, i);
    }
    assert_int_equal(dsdiff_get_dst_frame_size(file, FRAMES, &size), DSDIFF_ERROR_END_OF_DATA);
    assert_int_equal(dsdiff_read_dst_frame_at_index(file, FRAMES, data, sizeof(data), &size),
                     DSDIFF_ERROR_END_OF_DATA);

    /* Indexed reads leave the sequential position alone */
    assert_int_equal(dsdiff_read_dst_frame(file, data, sizeof(data), &size), DSDIFF_SUCCESS);
    assert_frame(data, size, 0);
    assert_int_equal(dsdiff_close(file), DSDIFF_SUCCESS);
}

static void test_dst_seek_then_read(void **state)
{
    (void)state;
    dsdiff_t *file = NULL;
    uint8_t data[256];
    uint32_t size;

    build_dst(1);
    assert_int_equal(open_blob(&file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_seek_dst_frame(file, 2), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_read_dst_frame(file, data, sizeof(data), &size), DSDIFF_SUCCESS);
    assert_frame(data, size, 2);
    assert_int_equal(dsdiff_read_dst_frame(file, data, sizeof(data), &size), DSDIFF_SUCCESS);
    assert_frame(data, size, 3);
    assert_int_equal(dsdiff_seek_dst_frame(file, 0), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_read_dst_frame(file, data, sizeof(data), &size), DSDIFF_SUCCESS);
    assert_frame(data, size, 0);
    assert_int_equal(dsdiff_seek_dst_frame(file, FRAMES), DSDIFF_ERROR_END_OF_DATA);
    assert_int_equal(dsdiff_close(file), DSDIFF_SUCCESS);
}

static void test_dst_crc(void **state)
{
    (void)state;
    dsdiff_t *file = NULL;
    uint8_t data[256], crc[4];
    uint32_t size, crc_size;
    int has_crc = 0;

    build_dst(1);
    assert_int_equal(open_blob(&file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_has_dst_crc(file, &has_crc), DSDIFF_SUCCESS);
    assert_int_equal(has_crc, 1);
    assert_int_equal(dsdiff_get_dst_crc_size(file, &crc_size), DSDIFF_SUCCESS);
    assert_int_equal(crc_size, 4);

    for (int i = 0; i < FRAMES; i++) {
        assert_int_equal(dsdiff_read_dst_frame_with_crc(file, data, sizeof(data), &size,
                                                        crc, sizeof(crc), &crc_size), DSDIFF_SUCCESS);
        assert_frame(data, size, i);
        assert_int_equal(crc_size, 4);
        assert_int_equal(crc[3], 0xc0 + i);
    }
    assert_int_equal(dsdiff_read_dst_frame_at_index_with_crc(file, 1, data, sizeof(data), &size,
                                                             crc, sizeof(crc), &crc_size), DSDIFF_SUCCESS);
    assert_frame(data, size, 1);
    assert_int_equal(crc[0], 0xc1);
    assert_int_equal(dsdiff_read_dst_frame_at_index_with_crc(file, 1, data, sizeof(data), &size,
                                                             crc, 3, &crc_size),
                     DSDIFF_ERROR_BUFFER_TOO_SMALL);
    assert_int_equal(dsdiff_close(file), DSDIFF_SUCCESS);
}

static void test_dst_frame_larger_than_buffer(void **state)
{
    (void)state;
    dsdiff_t *file = NULL;
    uint8_t *small = sa_malloc(99);
    uint8_t data[256];
    uint32_t size;

    build_dst(0);
    assert_int_equal(open_blob(&file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_read_dst_frame(file, small, 99, &size), DSDIFF_ERROR_BUFFER_TOO_SMALL);
    assert_int_equal(dsdiff_read_dst_frame_at_index(file, 0, small, 99, &size),
                     DSDIFF_ERROR_BUFFER_TOO_SMALL);

    /* The frame is still there for a caller that comes back with a larger buffer */
    assert_int_equal(dsdiff_read_dst_frame(file, data, sizeof(data), &size), DSDIFF_SUCCESS);
    assert_frame(data, size, 0);
    assert_int_equal(dsdiff_close(file), DSDIFF_SUCCESS);
    sa_free(small);
}

static void test_dst_frame_outside_its_container(void **state)
{
    (void)state;
    uint8_t data[256];
    uint32_t size;

    for (size_t i = 0; i < sizeof(bad_sizes) / sizeof(bad_sizes[0]); i++) {
        dsdiff_t *file = NULL;
        dst_layout_t layout = build_dst(0);
        dff_patch_size(&blob, layout.frames[2] - 12, bad_sizes[i]);
        assert_int_equal(open_blob(&file), DSDIFF_SUCCESS);
        for (int n = 0; n < 2; n++) {
            assert_int_equal(dsdiff_read_dst_frame(file, data, sizeof(data), &size), DSDIFF_SUCCESS);
        }
        assert_int_equal(dsdiff_read_dst_frame(file, data, sizeof(data), &size),
                         DSDIFF_ERROR_INVALID_CHUNK);
        assert_int_equal(dsdiff_close(file), DSDIFF_SUCCESS);
    }
}

static void test_dst_frame_information(void **state)
{
    (void)state;
    size_t form, dst;

    /* Frame rate 0 */
    form = dff_begin_form(&blob);
    dff_head(&blob, "DST ");
    dst = dff_begin(&blob, "DST ");
    dff_frte(&blob, 1, 0);
    dff_dstf(&blob, 1, 10);
    dff_end(&blob, dst);
    dff_end(&blob, form);
    assert_blob_fails(DSDIFF_ERROR_INVALID_FILE);

    /* No FRTE */
    form = dff_begin_form(&blob);
    dff_head(&blob, "DST ");
    dst = dff_begin(&blob, "DST ");
    dff_dstf(&blob, 1, 10);
    dff_end(&blob, dst);
    dff_end(&blob, form);
    assert_blob_fails(DSDIFF_ERROR_INVALID_FILE);

    /* Empty DST chunk */
    form = dff_begin_form(&blob);
    dff_head(&blob, "DST ");
    dst = dff_begin(&blob, "DST ");
    dff_end(&blob, dst);
    dff_end(&blob, form);
    assert_blob_fails(DSDIFF_ERROR_INVALID_FILE);
}

static void test_dst_index_does_not_match(void **state)
{
    (void)state;
    dsdiff_t *file = NULL;
    uint8_t data[256];
    uint32_t size;

    /* One entry short of the frame count */
    dst_layout_t layout = build_dst(0);
    dff_patch_size(&blob, layout.dsti, (FRAMES - 1) * 12);
    size_t rest = layout.dsti + 12 + (FRAMES - 1) * 12;
    memcpy(blob.data + rest, "XXXX\0\0\0\0\0\0\0\0", 12);
    assert_int_equal(open_blob(&file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_read_dst_frame_at_index(file, 0, data, sizeof(data), &size),
                     DSDIFF_ERROR_INVALID_CHUNK);
    assert_int_equal(dsdiff_seek_dst_frame(file, 0), DSDIFF_ERROR_INVALID_CHUNK);
    assert_int_equal(dsdiff_read_dst_frame(file, data, sizeof(data), &size), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_close(file), DSDIFF_SUCCESS);

    /* Offsets that are not the start of a frame */
    static const uint64_t offsets[] = { 0, 11, 12, 100, UINT64_MAX, 5000 };
    for (size_t i = 0; i < sizeof(offsets) / sizeof(offsets[0]); i++) {
        layout = build_dst(0);
        size_t end = blob.size;
        blob.size = layout.dsti + 12 + 12;
        dff_be(&blob, offsets[i], 8);
        blob.size = end;
        assert_int_equal(open_blob(&file), DSDIFF_SUCCESS);
        assert_int_equal(dsdiff_read_dst_frame_at_index(file, 1, data, sizeof(data), &size),
                         DSDIFF_ERROR_INVALID_CHUNK);
        assert_int_equal(dsdiff_read_dst_frame(file, data, sizeof(data), &size), DSDIFF_SUCCESS);
        assert_frame(data, size, 0);
        assert_int_equal(dsdiff_close(file), DSDIFF_SUCCESS);
    }
}

/* =============================================================================
 * Main Test Runner
 * ===========================================================================*/

static int group_teardown(void **state)
{
    (void)state;
    remove(TEST_FILE);
    return 0;
}

int main(void)
{
    const struct CMUnitTest tests[] = {
        cmocka_unit_test(test_reference_file_opens),
        cmocka_unit_test(test_truncated_file),
        cmocka_unit_test(test_oversized_chunks),
        cmocka_unit_test(test_oversized_diin_chunks),
        cmocka_unit_test(test_child_larger_than_parent),
        cmocka_unit_test(test_undersized_chunks),
        cmocka_unit_test(test_text_length_exceeds_chunk),
        cmocka_unit_test(test_comment_length_exceeds_chunk),
        cmocka_unit_test(test_comment_count_exceeds_chunk),
        cmocka_unit_test(test_missing_or_repeated_property),
        cmocka_unit_test(test_missing_top_level_chunk),
        cmocka_unit_test(test_repeated_top_level_chunk),
        cmocka_unit_test(test_audio_type_mismatch),
        cmocka_unit_test(test_invalid_sample_rate),
        cmocka_unit_test(test_invalid_channel_count),
        cmocka_unit_test(test_unsupported_compression),
        cmocka_unit_test(test_unknown_chunks_and_missing_final_pad),
        cmocka_unit_test(test_bytes_after_the_form_are_ignored),
        cmocka_unit_test(test_generic_channel_ids),
        cmocka_unit_test(test_repeated_metadata_keeps_the_last),
        cmocka_unit_test(test_dst_sequential_read_and_end),
        cmocka_unit_test(test_chunks_after_dst_audio),
        cmocka_unit_test(test_dst_seek_then_read),
        cmocka_unit_test(test_dst_crc),
        cmocka_unit_test(test_dst_frame_larger_than_buffer),
        cmocka_unit_test(test_dst_frame_outside_its_container),
        cmocka_unit_test(test_dst_frame_information),
        cmocka_unit_test(test_dst_index_does_not_match),
    };

    return cmocka_run_group_tests(tests, NULL, group_teardown);
}
