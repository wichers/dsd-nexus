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
 * @file test_sacd_reader.c
 * @brief libsacd on synthetic images: metadata, frames, and damaged discs
 */

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <setjmp.h>
#include <cmocka.h>

#include <stdlib.h>
#include <string.h>

#ifndef _WIN32
#include <iconv.h>
#endif

#include <libsacd/sacd.h>
#include <libsautil/mem.h>

#include "iso_builder.h"
#include "sacd_specification.h"

#define ISO_PATH "disc.iso"

static uint8_t s_expected[SACD_MAX_DST_SIZE];

static int open_image(sacd_t *ctx, const iso_image_t *image)
{
    assert_true(iso_write(image, ISO_PATH, 0, 0));
    return sacd_init(ctx, ISO_PATH, 1, 1);
}

/* Reads into a heap block of the documented size, so ASan sees over-runs */
static int read_frame(sacd_t *ctx, uint32_t frame, uint8_t **data, uint16_t *size)
{
    uint32_t count = 1;
    int ret;

    *data = malloc(SACD_MAX_DST_SIZE);
    assert_non_null(*data);
    *size = 0;
    ret = sacd_get_sound_data(ctx, *data, frame, &count, size);
    assert_int_equal(count, ret == SACD_OK ? 1 : 0);
    return ret;
}

static bool frame_matches(sacd_t *ctx, const iso_area_t *area, uint32_t frame)
{
    const size_t expected = area->get_frame(area->opaque, frame, s_expected);
    uint8_t *data;
    uint16_t size;
    const int ret = read_frame(ctx, frame, &data, &size);
    const bool matches =
        ret == SACD_OK && size == expected && memcmp(data, s_expected, size) == 0;

    /* A frame is either right or an error */
    assert_true(matches || ret == SACD_IO_ERROR);
    free(data);
    return matches;
}

static uint32_t count_bad_frames(sacd_t *ctx, const iso_area_t *area, uint32_t first,
                                 uint32_t count)
{
    uint32_t bad = 0;

    for (uint32_t frame = first; frame < first + count; frame++) {
        bad += !frame_matches(ctx, area, frame);
    }
    return bad;
}

static void assert_all_frames(sacd_t *ctx, const iso_area_t *area, uint32_t total)
{
    uint32_t play_time = 0;

    assert_int_equal(sacd_get_total_area_play_time(ctx, &play_time), SACD_OK);
    assert_int_equal(play_time, total);
    assert_int_equal(count_bad_frames(ctx, area, 0, total), 0);
    /* Out of order: every frame is found on its own */
    for (uint32_t i = 0; i < total; i++) {
        assert_true(frame_matches(ctx, area, (total - 1 - i) * 7 % total));
    }
}

/* Calls every getter; whatever is on the disc, they may only fail cleanly */
static void read_everything(sacd_t *ctx)
{
    channel_t types[2];
    uint16_t type_count = 2;
    uint8_t channels = 0;
    const char *text;
    volatile size_t length = 0;

    assert_int_equal(sacd_get_available_channel_types(ctx, types, &type_count), SACD_OK);
    assert_int_equal(sacd_get_master_text_channel_count(ctx, &channels), SACD_OK);
    for (uint8_t channel = 1; channel <= channels; channel++) {
        for (int type = 0; type < MAX_TEXT_TYPE_COUNT; type++) {
            if (sacd_get_album_text(ctx, channel, type, &text) == SACD_OK && text) {
                length += strlen(text);
            }
            if (sacd_get_disc_text(ctx, channel, type, &text) == SACD_OK && text) {
                length += strlen(text);
            }
        }
    }
    if (sacd_get_disc_manufacturer_info(ctx, &text) == SACD_OK) {
        length += strlen(text);
    }

    for (uint16_t i = 0; i < type_count; i++) {
        uint32_t total = 0;
        uint8_t tracks = 0;

        assert_int_equal(sacd_select_channel_type(ctx, types[i]), SACD_OK);
        assert_int_equal(sacd_get_track_count(ctx, &tracks), SACD_OK);
        assert_int_equal(sacd_get_total_area_play_time(ctx, &total), SACD_OK);
        assert_int_equal(sacd_get_area_text_channel_count(ctx, &channels), SACD_OK);

        for (unsigned int track = 1; track <= tracks; track++) {
            uint8_t index_count = 0;
            uint32_t value, sectors;
            uint16_t genre;
            uint8_t table;

            sacd_get_track_frame_length(ctx, (uint8_t)track, &value);
            sacd_get_track_pause(ctx, (uint8_t)track, &value);
            sacd_get_track_sectors(ctx, (uint8_t)track, &value, &sectors);
            sacd_get_track_genre(ctx, (uint8_t)track, &table, &genre);
            if (sacd_genre_string(table, genre)) {
                length += strlen(sacd_genre_string(table, genre));
            }
            sacd_get_track_index_count(ctx, (uint8_t)track, &index_count);
            for (unsigned int index = 1; index <= index_count; index++) {
                sacd_get_track_index_start(ctx, (uint8_t)track, (uint8_t)index, &value);
                sacd_get_track_index_end(ctx, (uint8_t)track, (uint8_t)index, &value);
            }
            for (uint8_t channel = 0; channel <= MAX_TEXT_CHANNEL_COUNT; channel++) {
                if (sacd_get_track_text(ctx, (uint8_t)track, channel, TRACK_TYPE_TITLE,
                                        &text) == SACD_OK) {
                    length += strlen(text);
                }
            }
        }

        for (uint32_t frame = 0; frame < total && frame < 90; frame++) {
            uint8_t *data;
            uint16_t size;

            read_frame(ctx, frame, &data, &size);
            free(data);
        }
    }
}

/* ---- Valid discs ---- */

static void check_format(int channels, frame_format_t format, int header, int trailer)
{
    iso_disc_t disc;
    iso_image_t image;
    iso_area_t *area;
    sacd_t *ctx = sacd_create();
    uint32_t total;
    uint16_t channel_count = 0;

    iso_default_disc(&disc, format);
    if (channels != 2) {
        disc.multichannel = disc.stereo;
        disc.stereo.channels = 0;
    }
    area = channels == 2 ? &disc.stereo : &disc.multichannel;
    area->channels = channels;
    area->opaque = area;
    iso_build(&disc, &image);
    total = channels == 2 ? image.stereo.total_frames : image.multichannel.total_frames;

    assert_true(iso_write(&image, ISO_PATH, header, trailer));
    assert_int_equal(sacd_init(ctx, ISO_PATH, 1, 1), SACD_OK);
    assert_int_equal(sacd_get_area_channel_count(ctx, &channel_count), SACD_OK);
    assert_int_equal(channel_count, channels);
    assert_all_frames(ctx, area, total);

    sacd_destroy(ctx);
    iso_free(&image);
}

static void test_dsd_formats(void **state)
{
    (void)state;
    check_format(2, FRAME_FORMAT_DSD_3_IN_14, 0, 0);
    check_format(2, FRAME_FORMAT_DSD_3_IN_16, 0, 0);
}

static void test_dst_channel_counts(void **state)
{
    (void)state;
    check_format(2, FRAME_FORMAT_DST, 0, 0);
    check_format(5, FRAME_FORMAT_DST, 0, 0);
    check_format(6, FRAME_FORMAT_DST, 0, 0);
}

static void test_sectors_with_headers(void **state)
{
    (void)state;
    check_format(2, FRAME_FORMAT_DST, 6, 0);
    check_format(2, FRAME_FORMAT_DSD_3_IN_14, 12, 4);
}

static size_t largest_frame(void *opaque, uint32_t frame, uint8_t *data)
{
    (void)opaque;
    memset(data, (int)(frame & 0x7F), SACD_MAX_DST_SIZE);
    return SACD_MAX_DST_SIZE;
}

static void test_uncompressed_six_channel_frames(void **state)
{
    iso_disc_t disc;
    iso_image_t image;
    sacd_t *ctx = sacd_create();

    (void)state;
    iso_default_disc(&disc, FRAME_FORMAT_DST);
    disc.multichannel = disc.stereo;
    disc.multichannel.channels = 6;
    disc.multichannel.get_frame = largest_frame;
    disc.stereo.channels = 0;
    iso_build(&disc, &image);
    assert_int_equal(open_image(ctx, &image), SACD_OK);
    assert_all_frames(ctx, &disc.multichannel, image.multichannel.total_frames);
    sacd_destroy(ctx);
    iso_free(&image);
}

static void test_supplementary_data_is_separate(void **state)
{
    iso_disc_t disc;
    iso_image_t image;
    sacd_t *ctx = sacd_create();
    uint8_t *data = malloc(SACD_MAX_SUPPLEMENTARY_SIZE);
    uint32_t count = 1;
    uint16_t size = 0;

    (void)state;
    iso_default_disc(&disc, FRAME_FORMAT_DST);
    disc.stereo.supplementary_size = 700;
    iso_build(&disc, &image);
    assert_int_equal(open_image(ctx, &image), SACD_OK);
    assert_all_frames(ctx, &disc.stereo, image.stereo.total_frames);

    assert_int_equal(sacd_get_supplementary_data(ctx, data, 33, &count, &size), SACD_OK);
    assert_int_equal(size, 700);
    assert_int_equal(data[0], 0x5A);
    assert_int_equal(data[699], 0x5A);
    free(data);
    sacd_destroy(ctx);
    iso_free(&image);
}

static void test_metadata(void **state)
{
    static const iso_track_t tracks[3] = {
        {.pause = 2, .frames = 20, .title = "Caf\xE9", .performer = "One"},
        {.pause = 3, .frames = 30, .performer = "Only a performer", .index2 = 12},
        {.frames = 10, .title = "Last", .title2 = "ABC\\~"},
    };
    iso_disc_t disc;
    iso_image_t image;
    sacd_t *ctx = sacd_create();
    const char *text = NULL;
    area_isrc_t isrc;
    uint32_t value;
    uint16_t year, genre;
    uint8_t month, day, count, table;

    (void)state;
    iso_default_disc(&disc, FRAME_FORMAT_DST);
    disc.text_channels = 2;
    disc.stereo.tracks = tracks;
    disc.stereo.track_count = 3;
    iso_build(&disc, &image);
    assert_int_equal(open_image(ctx, &image), SACD_OK);

    assert_int_equal(sacd_get_album_text(ctx, 1, ALBUM_TEXT_TYPE_TITLE, &text), SACD_OK);
    assert_string_equal(text, "Test album");
    assert_int_equal(sacd_get_album_text(ctx, 1, ALBUM_TEXT_TYPE_PUBLISHER, &text), SACD_OK);
    assert_null(text);
    assert_int_equal(sacd_get_album_catalog_num(ctx, &text), SACD_OK);
    assert_string_equal(text, "TEST-0001");
    assert_int_equal(sacd_get_disc_date(ctx, &year, &month, &day), SACD_OK);
    assert_int_equal(year * 10000 + month * 100 + day, 20040506);
    assert_int_equal(sacd_get_album_genre(ctx, 1, &table, &genre), SACD_OK);
    assert_string_equal(sacd_genre_string(table, genre), "Jazz");

    assert_int_equal(sacd_get_track_count(ctx, &count), SACD_OK);
    assert_int_equal(count, 3);
    assert_int_equal(sacd_get_track_text(ctx, 1, 1, TRACK_TYPE_TITLE, &text), SACD_OK);
    assert_string_equal(text, "Caf\xC3\xA9");
    assert_int_equal(sacd_get_track_text(ctx, 1, 1, TRACK_TYPE_PERFORMER, &text), SACD_OK);
    assert_string_equal(text, "One");
    assert_int_equal(sacd_get_track_text(ctx, 2, 1, TRACK_TYPE_TITLE, &text),
                     SACD_ITEM_NOT_AVAILABLE);
    assert_int_equal(sacd_get_track_text(ctx, 2, 1, TRACK_TYPE_PERFORMER, &text), SACD_OK);
    assert_string_equal(text, "Only a performer");
    assert_int_equal(sacd_get_track_text(ctx, 2, 2, TRACK_TYPE_TITLE, &text),
                     SACD_ITEM_NOT_AVAILABLE);
    assert_int_equal(sacd_get_track_text(ctx, 3, 2, TRACK_TYPE_TITLE, &text), SACD_OK);
    assert_string_equal(text, "ABC\\~");
    assert_int_equal(sacd_get_track_text(ctx, 1, 2, TRACK_TYPE_TITLE, &text),
                     SACD_ITEM_NOT_AVAILABLE);
    assert_int_equal(sacd_get_track_text(ctx, 1, 3, TRACK_TYPE_TITLE, &text),
                     SACD_ITEM_NOT_AVAILABLE);

    assert_int_equal(sacd_get_track_isrc_num(ctx, 3, &isrc), SACD_OK);
    assert_memory_equal(&isrc, "NLTST2600003", 12);
    assert_int_equal(sacd_get_track_frame_length(ctx, 2, &value), SACD_OK);
    assert_int_equal(value, 30);
    assert_int_equal(sacd_get_track_pause(ctx, 2, &value), SACD_OK);
    assert_int_equal(value, 3);

    assert_int_equal(sacd_get_track_index_count(ctx, 2, &count), SACD_OK);
    assert_int_equal(count, 2);
    assert_int_equal(sacd_get_track_index_start(ctx, 2, 1, &value), SACD_OK);
    assert_int_equal(value, 25);
    assert_int_equal(sacd_get_track_index_start(ctx, 2, 2, &value), SACD_OK);
    assert_int_equal(value, 37);
    assert_int_equal(sacd_get_track_index_count(ctx, 3, &count), SACD_OK);
    assert_int_equal(count, 1);

    sacd_destroy(ctx);
    iso_free(&image);
}

static void test_japanese_text(void **state)
{
    static const iso_track_t track = {.frames = 10, .title = "Test",
                                      .title2 = "\x83\x65\x83\x58\x83\x67"};
    iso_disc_t disc;
    iso_image_t image;
    sacd_t *ctx;
    const char *text = NULL;

    (void)state;
#ifndef _WIN32
    {
        iconv_t cd = iconv_open("UTF-8", "CP932");

        if (cd == (iconv_t)-1) {
            skip(); /* A system without the conversion tables */
        }
        iconv_close(cd);
    }
#endif
    ctx = sacd_create();
    iso_default_disc(&disc, FRAME_FORMAT_DST);
    disc.text_channels = 2;
    disc.stereo.tracks = &track;
    disc.stereo.track_count = 1;
    iso_build(&disc, &image);
    assert_int_equal(open_image(ctx, &image), SACD_OK);
    assert_int_equal(sacd_get_track_text(ctx, 1, 2, TRACK_TYPE_TITLE, &text), SACD_OK);
    assert_string_equal(text, "\xE3\x83\x86\xE3\x82\xB9\xE3\x83\x88");
    sacd_destroy(ctx);
    iso_free(&image);
}

static void test_most_tracks_possible(void **state)
{
    iso_track_t *tracks = calloc(ISO_MAX_TRACKS, sizeof(*tracks));
    iso_disc_t disc;
    iso_image_t image;
    sacd_t *ctx = sacd_create();
    const char *text = NULL;
    area_isrc_t isrc;
    uint32_t value;
    uint8_t count = 0;

    (void)state;
    for (int i = 0; i < ISO_MAX_TRACKS; i++) {
        tracks[i].frames = 2;
        tracks[i].title = i == ISO_MAX_TRACKS - 1 ? "The last one" : "Another one";
        tracks[i].title2 = tracks[i].title;
    }
    iso_default_disc(&disc, FRAME_FORMAT_DST);
    disc.text_channels = 2;
    disc.stereo.tracks = tracks;
    disc.stereo.track_count = ISO_MAX_TRACKS;
    iso_build(&disc, &image);
    assert_int_equal(open_image(ctx, &image), SACD_OK);
    assert_int_equal(sacd_get_track_count(ctx, &count), SACD_OK);
    assert_int_equal(count, ISO_MAX_TRACKS);
    assert_int_equal(sacd_get_track_text(ctx, 255, 2, TRACK_TYPE_TITLE, &text), SACD_OK);
    assert_string_equal(text, "The last one");
    assert_int_equal(sacd_get_track_isrc_num(ctx, 255, &isrc), SACD_OK);
    assert_memory_equal(&isrc, "NLTST2600255", 12);
    assert_int_equal(sacd_get_track_index_start(ctx, 255, 1, &value), SACD_OK);
    assert_int_equal(value, 508);
    read_everything(ctx);
    sacd_destroy(ctx);
    iso_free(&image);
    free(tracks);
}

static void test_two_areas(void **state)
{
    iso_disc_t disc;
    iso_image_t image;
    sacd_t *ctx = sacd_create();
    channel_t types[2];
    uint16_t type_count = 2;

    (void)state;
    iso_default_disc(&disc, FRAME_FORMAT_DSD_3_IN_14);
    disc.multichannel = disc.stereo;
    disc.multichannel.channels = 6;
    disc.multichannel.format = FRAME_FORMAT_DST;
    disc.multichannel.opaque = &disc.multichannel;
    iso_build(&disc, &image);
    assert_int_equal(open_image(ctx, &image), SACD_OK);
    assert_int_equal(sacd_get_available_channel_types(ctx, types, &type_count), SACD_OK);
    assert_int_equal(type_count, 2);

    /* Switching between areas must not mix up their positions */
    for (uint32_t frame = 0; frame < image.stereo.total_frames; frame++) {
        assert_int_equal(sacd_select_channel_type(ctx, TWO_CHANNEL), SACD_OK);
        assert_true(frame_matches(ctx, &disc.stereo, frame));
        assert_int_equal(sacd_select_channel_type(ctx, MULTI_CHANNEL), SACD_OK);
        assert_true(frame_matches(ctx, &disc.multichannel, frame));
    }
    sacd_destroy(ctx);
    iso_free(&image);
}

static void check_read_at_position(sacd_t *ctx, const iso_area_t *area, uint32_t requested,
                                   uint32_t expected_frame, uint32_t expected_count)
{
    uint8_t *data = malloc((size_t)requested * SACD_MAX_DST_SIZE);
    uint16_t *sizes = calloc(requested, sizeof(*sizes));
    uint32_t count = requested, position;
    size_t offset = 0;

    assert_non_null(data);
    assert_non_null(sizes);
    assert_int_equal(sacd_get_current_frame_num(ctx, &position), SACD_OK);
    assert_int_equal(position, expected_frame);
    assert_int_equal(sacd_get_sound_data(ctx, data, FRAME_START_USE_CURRENT, &count, sizes),
                     SACD_OK);
    assert_int_equal(count, expected_count);
    for (uint32_t i = 0; i < count; i++) {
        const size_t size = iso_pattern_frame((void *)area, expected_frame + i, s_expected);

        assert_int_equal(sizes[i], size);
        assert_memory_equal(data + offset, s_expected, size);
        offset += size;
    }
    assert_int_equal(sacd_get_current_frame_num(ctx, &position), SACD_OK);
    assert_int_equal(position, expected_frame + expected_count);
    free(sizes);
    free(data);
}

/* The way a player reads: seek once, then always the next frames */
static void test_playback_position(void **state)
{
    iso_disc_t disc;
    iso_image_t image;
    sacd_t *ctx = sacd_create();
    uint32_t total, position, start;

    (void)state;
    iso_default_disc(&disc, FRAME_FORMAT_DSD_3_IN_14);
    disc.multichannel = disc.stereo;
    disc.multichannel.channels = 6;
    disc.multichannel.format = FRAME_FORMAT_DST;
    disc.multichannel.opaque = &disc.multichannel;
    iso_build(&disc, &image);
    assert_int_equal(sacd_get_current_frame_num(ctx, &position), SACD_UNINITIALIZED);
    assert_int_equal(open_image(ctx, &image), SACD_OK);
    total = image.stereo.total_frames;

    assert_int_equal(sacd_select_channel_type(ctx, TWO_CHANNEL), SACD_OK);
    check_read_at_position(ctx, &disc.stereo, 3, 0, 3);
    check_read_at_position(ctx, &disc.stereo, 2, 3, 2);

    assert_int_equal(sacd_select_channel_type(ctx, MULTI_CHANNEL), SACD_OK);
    assert_int_equal(sacd_get_track_index_start(ctx, 2, 1, &start), SACD_OK);
    assert_int_equal(sacd_set_current_frame_num(ctx, start), SACD_OK);
    check_read_at_position(ctx, &disc.multichannel, 1, start, 1);

    /* Reading elsewhere does not move the position */
    assert_true(frame_matches(ctx, &disc.multichannel, 0));
    assert_int_equal(sacd_select_channel_type(ctx, TWO_CHANNEL), SACD_OK);
    check_read_at_position(ctx, &disc.stereo, 1, 5, 1);

    assert_int_equal(sacd_set_current_frame_num(ctx, total - 2), SACD_OK);
    check_read_at_position(ctx, &disc.stereo, 5, total - 2, 2);
    check_read_at_position(ctx, &disc.stereo, 5, total, 0);
    assert_int_equal(sacd_set_current_frame_num(ctx, total + 1), SACD_INVALID_ARGUMENT);
    sacd_destroy(ctx);
    iso_free(&image);
}

static void assert_name(char *name, const char *expected)
{
    assert_non_null(name);
    assert_string_equal(name, expected);
    sa_free(name);
}

static void test_names(void **state)
{
    static const iso_track_t tracks[4] = {
        {.frames = 5, .title = "One/Two", .performer = "Anna; Bert"},
        {.frames = 5, .title = "Second"},
        {.frames = 5, .performer = "Anna"},
        {.frames = 5},
    };
    iso_disc_t disc;
    iso_image_t image;
    sacd_t *ctx = sacd_create();
    uint32_t start;
    uint16_t length;

    (void)state;
    assert_null(sacd_get_album_dir(ctx, SACD_PATH_TITLE_ONLY, 1));
    assert_null(sacd_get_track_filename(ctx, 1, SACD_TRACK_NUM_ONLY, 1));
    assert_string_equal(sacd_get_speaker_config_string(ctx), "Unknown");
    assert_string_equal(sacd_get_frame_format_string(NULL), "Unknown");

    iso_default_disc(&disc, FRAME_FORMAT_DSD_3_IN_14);
    disc.stereo.tracks = tracks;
    disc.stereo.track_count = 4;
    iso_build(&disc, &image);
    assert_int_equal(open_image(ctx, &image), SACD_OK);
    assert_name(sacd_get_album_dir(ctx, SACD_PATH_TITLE_ONLY, 1), "Test album");
    assert_name(sacd_get_album_dir(ctx, SACD_PATH_ARTIST_TITLE, 1), "Test artist - Test album");
    assert_name(sacd_get_album_path(ctx, SACD_PATH_YEAR_ARTIST_TITLE, 1),
                "2004 - Test artist - Test album");
    assert_name(sacd_get_track_filename(ctx, 1, SACD_TRACK_NUM_ONLY, 1), "01");
    assert_name(sacd_get_track_filename(ctx, 1, SACD_TRACK_NUM_TITLE, 1), "01 - One_Two");
    assert_name(sacd_get_track_filename(ctx, 1, SACD_TRACK_NUM_ARTIST_TITLE, 1),
                "01 - Anna - One_Two");
    assert_name(sacd_get_track_filename(ctx, 2, SACD_TRACK_NUM_ARTIST_TITLE, 1),
                "02 - Test artist - Second");
    assert_name(sacd_get_track_filename(ctx, 3, SACD_TRACK_NUM_TITLE, 1), "03 - Track 3");
    assert_name(sacd_get_track_filename(ctx, 3, SACD_TRACK_NUM_ARTIST_TITLE, 1), "03 - Anna");
    assert_null(sacd_get_track_filename(ctx, 0, SACD_TRACK_NUM_TITLE, 1));
    assert_null(sacd_get_track_filename(ctx, 5, SACD_TRACK_NUM_TITLE, 1));
    assert_string_equal(sacd_get_speaker_config_string(ctx), "2.0 Stereo");
    assert_string_equal(sacd_get_frame_format_string(ctx), "DSD (3-in-14)");
    assert_int_equal(sacd_get_track_area_sector_range(ctx, TWO_CHANNEL, &start, &length),
                     SACD_OK);
    assert_int_equal(start, image.stereo.toc[0]);
    assert_int_equal(length, ISO_AREA_SECTORS);
    assert_int_equal(sacd_get_track_area_sector_range(ctx, MULTI_CHANNEL, &start, &length),
                     SACD_OK);
    assert_int_equal(start, 0);
    iso_free(&image);

    disc.disc_number = 2;
    disc.disc_count = 3;
    iso_build(&disc, &image);
    assert_int_equal(open_image(ctx, &image), SACD_OK);
    assert_name(sacd_get_album_dir(ctx, SACD_PATH_TITLE_ONLY, 1), "Test album (Disc 2 of 3)");
    assert_name(sacd_get_album_path(ctx, SACD_PATH_TITLE_ONLY, 1), "Test album/Disc 2");
    sacd_destroy(ctx);
    iso_free(&image);
}

static void test_raw_sectors(void **state)
{
    iso_disc_t disc;
    iso_image_t image;
    sacd_t *ctx = sacd_create();
    uint32_t total = 0, sectors_read = 0;
    uint8_t *data;

    (void)state;
    iso_default_disc(&disc, FRAME_FORMAT_DST);
    iso_build(&disc, &image);
    assert_true(iso_write(&image, ISO_PATH, 12, 4));
    assert_int_equal(sacd_init(ctx, ISO_PATH, 1, 1), SACD_OK);
    assert_int_equal(sacd_get_total_sectors(ctx, &total), SACD_OK);
    assert_int_equal(total, image.sectors);

    data = malloc((size_t)total * ISO_SECTOR);
    assert_int_equal(sacd_read_raw_sectors(ctx, 0, total, data, &sectors_read), SACD_OK);
    assert_int_equal(sectors_read, total);
    assert_memory_equal(data, image.data, (size_t)total * ISO_SECTOR);
    assert_int_equal(sacd_read_raw_sectors(ctx, total, 1, data, &sectors_read), SACD_IO_ERROR);
    assert_int_equal(sectors_read, 0);
    assert_int_equal(sacd_read_raw_sectors(ctx, total - 1, 2, data, &sectors_read), SACD_IO_ERROR);
    assert_int_equal(sectors_read, 0);
    free(data);
    sacd_destroy(ctx);
    iso_free(&image);
}

static void test_arguments_are_checked(void **state)
{
    iso_disc_t disc;
    iso_image_t image;
    sacd_t *ctx = sacd_create();
    uint8_t *data = malloc(SACD_MAX_DST_SIZE);
    uint32_t count = 1;
    uint16_t size;
    int sectors;
    uint32_t lsn;

    (void)state;
    assert_int_equal(sacd_get_sound_data(ctx, data, 0, &count, &size), SACD_UNINITIALIZED);
    assert_int_equal(count, 0);

    iso_default_disc(&disc, FRAME_FORMAT_DST);
    iso_build(&disc, &image);
    assert_int_equal(open_image(ctx, &image), SACD_OK);
    count = 1;
    assert_int_equal(sacd_get_sound_data(ctx, data, 80, &count, &size), SACD_INVALID_ARGUMENT);
    assert_int_equal(count, 0);
    count = 1;
    assert_int_equal(sacd_get_sound_data(ctx, data, UINT32_MAX - 1, &count, &size),
                     SACD_INVALID_ARGUMENT);
    count = UINT32_MAX;
    assert_int_equal(sacd_get_sound_data(ctx, data, 2, &count, &size), SACD_INVALID_ARGUMENT);
    assert_int_equal(sacd_get_frame_sector_range(ctx, 80, &lsn, &sectors),
                     SACD_INVALID_ARGUMENT);
    assert_int_equal(sacd_get_frame_sector_range(ctx, 0, &lsn, &sectors), SACD_OK);
    assert_int_equal(lsn, image.stereo.audio_start);

    /* Opening something else drops the first disc, also when that fails */
    assert_int_equal(sacd_init(ctx, "absent.iso", 1, 1), SACD_IO_ERROR);
    count = 1;
    assert_int_equal(sacd_get_sound_data(ctx, data, 0, &count, &size), SACD_UNINITIALIZED);
    assert_int_equal(sacd_init(ctx, ISO_PATH, 1, 1), SACD_OK);
    assert_int_equal(sacd_init(ctx, ISO_PATH, 1, 1), SACD_OK);
    assert_all_frames(ctx, &disc.stereo, image.stereo.total_frames);

    free(data);
    sacd_destroy(ctx);
    iso_free(&image);
}

/* ---- Damaged discs ---- */

static void test_backup_copies(void **state)
{
    iso_disc_t disc;
    iso_image_t image;
    sacd_t *ctx = sacd_create();

    (void)state;
    iso_default_disc(&disc, FRAME_FORMAT_DST);
    iso_build(&disc, &image);

    memset(iso_sector(&image, ISO_MASTER_TOC_LSN), 0, ISO_SECTOR);
    memset(iso_sector(&image, ISO_MASTER_TOC_LSN + ISO_MASTER_TOC_STEP), 0xFF, ISO_SECTOR);
    memset(iso_sector(&image, image.stereo.toc[0] + ISO_AREA_TRACK_TIMES), 0, ISO_SECTOR);
    assert_int_equal(open_image(ctx, &image), SACD_OK);
    assert_all_frames(ctx, &disc.stereo, image.stereo.total_frames);

    memset(iso_sector(&image, image.stereo.toc[1]), 0, ISO_SECTOR);
    assert_int_equal(open_image(ctx, &image), SACD_INVALID_FORMAT);

    sacd_destroy(ctx);
    iso_free(&image);
}

static void test_one_damaged_area(void **state)
{
    iso_disc_t disc;
    iso_image_t image;
    sacd_t *ctx = sacd_create();
    channel_t types[2];
    uint16_t type_count = 2;

    (void)state;
    iso_default_disc(&disc, FRAME_FORMAT_DST);
    disc.multichannel = disc.stereo;
    disc.multichannel.channels = 5;
    disc.multichannel.opaque = &disc.multichannel;
    iso_build(&disc, &image);
    memset(iso_sector(&image, image.multichannel.toc[0]), 0, ISO_SECTOR);
    memset(iso_sector(&image, image.multichannel.toc[1]), 0, ISO_SECTOR);

    assert_int_equal(open_image(ctx, &image), SACD_OK);
    assert_int_equal(sacd_get_available_channel_types(ctx, types, &type_count), SACD_OK);
    assert_int_equal(type_count, 1);
    assert_int_equal(types[0], TWO_CHANNEL);
    assert_int_equal(sacd_select_channel_type(ctx, MULTI_CHANNEL), SACD_NOT_AVAILABLE);
    assert_all_frames(ctx, &disc.stereo, image.stereo.total_frames);
    sacd_destroy(ctx);
    iso_free(&image);
}

static void test_not_a_disc(void **state)
{
    static uint8_t zeros[ISO_SECTOR * 600];
    iso_image_t image = {.data = zeros, .sectors = 600};
    sacd_t *ctx = sacd_create();

    (void)state;
    assert_int_equal(open_image(ctx, &image), SACD_INVALID_FORMAT);
    image.sectors = 3;
    assert_int_equal(open_image(ctx, &image), SACD_IO_ERROR);
    image.sectors = 0;
    assert_int_equal(open_image(ctx, &image), SACD_IO_ERROR);
    sacd_destroy(ctx);
}

static void test_truncated_image(void **state)
{
    static const iso_track_t track = {.frames = 200, .title = "Long"};
    const frame_format_t formats[2] = {FRAME_FORMAT_DST, FRAME_FORMAT_DSD_3_IN_14};

    (void)state;
    for (int i = 0; i < 2; i++) {
        iso_disc_t disc;
        iso_image_t image;
        sacd_t *ctx = sacd_create();
        uint32_t bad, lsn;
        int sectors;

        iso_default_disc(&disc, formats[i]);
        disc.stereo.tracks = &track;
        disc.stereo.track_count = 1;
        iso_build(&disc, &image);
        image.sectors = image.stereo.audio_start +
                        (image.stereo.audio_end - image.stereo.audio_start) / 2;
        assert_int_equal(open_image(ctx, &image), SACD_OK);

        bad = count_bad_frames(ctx, &disc.stereo, 0, 200);
        assert_uint_in_range(bad, 80, 120);
        assert_int_equal(count_bad_frames(ctx, &disc.stereo, 200 - bad, bad), bad);
        /* The last good frame ends where the image does */
        assert_int_equal(sacd_get_frame_sector_range(ctx, 199 - bad, &lsn, &sectors), SACD_OK);
        assert_uint_in_range(lsn + (uint32_t)sectors, image.sectors - 8, image.sectors);
        sacd_destroy(ctx);
        iso_free(&image);
    }
}

static void test_unreadable_spot_costs_only_its_frames(void **state)
{
    static const iso_track_t track = {.frames = 400, .title = "Long"};

    (void)state;
    for (int with_access_list = 0; with_access_list < 2; with_access_list++) {
        iso_disc_t disc;
        iso_image_t image;
        sacd_t *ctx = sacd_create();
        uint32_t spot;

        iso_default_disc(&disc, FRAME_FORMAT_DST);
        disc.stereo.tracks = &track;
        disc.stereo.track_count = 1;
        iso_build(&disc, &image);
        if (!with_access_list) {
            for (int copy = 0; copy < 2; copy++) {
                memset(iso_sector(&image, image.stereo.toc[copy] + ISO_AREA_ACCESS_LIST), 0,
                       ISO_SECTOR);
            }
        }
        spot = image.stereo.audio_start + (image.stereo.audio_end - image.stereo.audio_start) / 3;
        memset(iso_sector(&image, spot), 0, 4 * ISO_SECTOR);

        assert_int_equal(open_image(ctx, &image), SACD_OK);
        assert_uint_in_range(count_bad_frames(ctx, &disc.stereo, 0, 400), 1, 8);
        assert_true(frame_matches(ctx, &disc.stereo, 399));
        assert_true(frame_matches(ctx, &disc.stereo, 0));
        assert_int_equal(count_bad_frames(ctx, &disc.stereo, 200, 200), 0);
        sacd_destroy(ctx);
        iso_free(&image);
    }
}

/* A hole of any size costs the frames in it, not those on one side of it */
static void test_large_hole_costs_only_its_frames(void **state)
{
    static const iso_track_t track = {.frames = 1200, .title = "Long"};

    (void)state;
    for (uint32_t position = 1; position <= 5; position++) {
        iso_disc_t disc;
        iso_image_t image;
        sacd_t *ctx = sacd_create();
        uint32_t spot, bad, last_bad = 0, first_bad = 1200;

        iso_default_disc(&disc, FRAME_FORMAT_DST);
        disc.stereo.tracks = &track;
        disc.stereo.track_count = 1;
        iso_build(&disc, &image);
        for (int copy = 0; copy < 2; copy++) {
            memset(iso_sector(&image, image.stereo.toc[copy] + ISO_AREA_ACCESS_LIST), 0, ISO_SECTOR);
        }
        spot = image.stereo.audio_start +
               (image.stereo.audio_end - image.stereo.audio_start) * position / 6;
        memset(iso_sector(&image, spot), 0, 300 * ISO_SECTOR);

        assert_int_equal(open_image(ctx, &image), SACD_OK);
        bad = 0;
        /* Backwards, so that every frame is searched for */
        for (uint32_t frame = 1200; frame-- > 0;) {
            if (!frame_matches(ctx, &disc.stereo, frame)) {
                bad++;
                first_bad = frame;
                last_bad = last_bad ? last_bad : frame;
            }
        }
        assert_true(bad > 0);
        assert_int_equal(last_bad - first_bad + 1, bad);
        assert_true(bad <= 302);
        sacd_destroy(ctx);
        iso_free(&image);
    }
}

static void put_u16(uint8_t *out, unsigned int value)
{
    out[0] = (uint8_t)(value >> 8);
    out[1] = (uint8_t)value;
}

/* Optional parts of the TOC may point anywhere; the audio stays available */
static void test_damaged_optional_sections(void **state)
{
    static const size_t pointers[] = {
        offsetof(area_data_t, track_text_ptr),
        offsetof(area_data_t, index_list_ptr),
        offsetof(area_data_t, access_list_ptr),
    };
    static const unsigned int values[] = {
        1, ISO_AREA_SECTORS - 1, ISO_AREA_SECTORS, 0xFFFF
    };

    (void)state;
    for (size_t p = 0; p < sizeof(pointers) / sizeof(pointers[0]); p++) {
        for (size_t v = 0; v < sizeof(values) / sizeof(values[0]); v++) {
            iso_disc_t disc;
            iso_image_t image;
            sacd_t *ctx = sacd_create();

            iso_default_disc(&disc, FRAME_FORMAT_DST);
            iso_build(&disc, &image);
            put_u16(iso_sector(&image, image.stereo.toc[0]) + pointers[p], values[v]);
            assert_int_equal(open_image(ctx, &image), SACD_OK);
            read_everything(ctx);
            assert_all_frames(ctx, &disc.stereo, image.stereo.total_frames);
            sacd_destroy(ctx);
            iso_free(&image);
        }
    }
}

static void test_damaged_track_texts(void **state)
{
    const uint32_t size = ISO_AREA_TEXT_SECTORS * ISO_SECTOR;
    iso_disc_t disc;
    iso_image_t image;
    sacd_t *ctx = sacd_create();
    uint8_t *texts;

    (void)state;
    iso_default_disc(&disc, FRAME_FORMAT_DST);
    iso_build(&disc, &image);
    texts = iso_sector(&image, image.stereo.toc[0] + ISO_AREA_TEXTS);

    /* 255 items that run into the end of the TOC without a terminator */
    put_u16(texts + 8, size - 40);
    memset(texts + size - 40, 0xFF, 40);
    /* An item count in the very last byte */
    put_u16(texts + 10, size - 1);
    assert_int_equal(open_image(ctx, &image), SACD_OK);
    read_everything(ctx);
    assert_all_frames(ctx, &disc.stereo, image.stereo.total_frames);
    sacd_destroy(ctx);
    iso_free(&image);
}

/* Damages random bytes of what the reader parses; it may fail, but not misbehave */
static void test_random_damage(void **state)
{
    uint32_t seed = 1;

    (void)state;
    for (int format = 0; format < 2; format++) {
        iso_disc_t disc;
        iso_image_t image;
        iso_image_t damaged;
        size_t size;

        iso_default_disc(&disc, format ? FRAME_FORMAT_DSD_3_IN_16 : FRAME_FORMAT_DST);
        disc.text_channels = 2;
        disc.multichannel = disc.stereo;
        disc.multichannel.format = FRAME_FORMAT_DST;
        disc.multichannel.channels = 6;
        disc.multichannel.opaque = &disc.multichannel;
        iso_build(&disc, &image);
        size = (size_t)image.sectors * ISO_SECTOR;
        damaged = image;
        damaged.data = malloc(size);

        for (int round = 0; round < 60; round++) {
            const uint32_t areas[5] = {
                ISO_MASTER_TOC_LSN, image.stereo.toc[0], image.multichannel.toc[0],
                image.stereo.audio_start, image.multichannel.audio_start
            };
            sacd_t *ctx = sacd_create();

            memcpy(damaged.data, image.data, size);
            for (int i = 0; i < 40; i++) {
                uint32_t lsn, offset;

                seed = seed * 1103515245u + 12345u;
                lsn = areas[(seed >> 8) % 5];
                /* Mostly the fixed tables, which are dense in the first sectors */
                lsn += (seed >> 16) % (i % 4 ? 3 : ISO_AREA_SECTORS);
                seed = seed * 1103515245u + 12345u;
                offset = (seed >> 8) % (i % 2 ? 200 : ISO_SECTOR);
                /* Keep the signatures, or little else is read */
                if (offset >= 8 && lsn < image.sectors) {
                    iso_sector(&damaged, lsn)[offset] = (uint8_t)(seed >> 24);
                }
            }
            if (open_image(ctx, &damaged) == SACD_OK) {
                read_everything(ctx);
            }
            sacd_destroy(ctx);
        }
        free(damaged.data);
        iso_free(&image);
    }
}

static void test_source_types(void **state)
{
    static const struct {
        const char *path;
        sacd_source_type_t type;
    } sources[] = {
        {"192.168.1.100:2002", SACD_SOURCE_NETWORK},
        {"player:2002", SACD_SOURCE_NETWORK},
        {"192.168.1.100", SACD_SOURCE_FILE},
        {"192.168.1.100:", SACD_SOURCE_FILE},
        {"192.168.1.100:99999", SACD_SOURCE_FILE},
        {"music/12:30", SACD_SOURCE_FILE},
        {"disc.iso", SACD_SOURCE_FILE},
        {"", SACD_SOURCE_FILE},
        {NULL, SACD_SOURCE_FILE},
#ifdef _WIN32
        {"D:", SACD_SOURCE_DRIVE},
        {"D:\\", SACD_SOURCE_DRIVE},
        {"\\\\.\\CdRom0", SACD_SOURCE_DRIVE},
        {"D:\\disc.iso", SACD_SOURCE_FILE},
#else
        {"/dev/sr0", SACD_SOURCE_DRIVE},
        {"/home/disc.iso", SACD_SOURCE_FILE},
#endif
    };
    (void)state;

    for (size_t i = 0; i < sizeof(sources) / sizeof(sources[0]); i++) {
        assert_int_equal(sacd_get_source_type(sources[i].path), sources[i].type);
    }
}

int main(void)
{
    const struct CMUnitTest tests[] = {
        cmocka_unit_test(test_source_types),
        cmocka_unit_test(test_dsd_formats),
        cmocka_unit_test(test_dst_channel_counts),
        cmocka_unit_test(test_sectors_with_headers),
        cmocka_unit_test(test_uncompressed_six_channel_frames),
        cmocka_unit_test(test_supplementary_data_is_separate),
        cmocka_unit_test(test_metadata),
        cmocka_unit_test(test_japanese_text),
        cmocka_unit_test(test_most_tracks_possible),
        cmocka_unit_test(test_two_areas),
        cmocka_unit_test(test_playback_position),
        cmocka_unit_test(test_names),
        cmocka_unit_test(test_raw_sectors),
        cmocka_unit_test(test_arguments_are_checked),
        cmocka_unit_test(test_backup_copies),
        cmocka_unit_test(test_one_damaged_area),
        cmocka_unit_test(test_not_a_disc),
        cmocka_unit_test(test_truncated_image),
        cmocka_unit_test(test_unreadable_spot_costs_only_its_frames),
        cmocka_unit_test(test_large_hole_costs_only_its_frames),
        cmocka_unit_test(test_damaged_optional_sections),
        cmocka_unit_test(test_damaged_track_texts),
        cmocka_unit_test(test_random_damage),
    };

    return cmocka_run_group_tests(tests, NULL, NULL);
}
