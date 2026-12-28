/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Tests for one SACD image as DSF files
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

#include <setjmp.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>

#include <cmocka.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include <libsacdvfs/sacd_vfs.h>
#include <libsautil/compat.h>
#include <libsautil/macros.h>
#include <libsautil/mem.h>
#include <libsautil/sa_path.h>
#include <libsautil/sa_threads.h>
#include <libsautil/sa_tpool.h>

#include "dsf_expected.h"
#include "iso_builder.h"
#include "sacd_specification.h"
#include "vfs_audio.h"

#ifdef _WIN32
#include <direct.h>
#define remove_directory _rmdir
#else
#include <unistd.h>
#define remove_directory rmdir
#endif

#define ISO_PATH "disc.iso"
#define SIDECAR_PATH ISO_PATH ".xml"

#define PAUSE 5
#define FRAMES 60
#define LONG_FRAMES 600 /* Enough for all sizes of the read window */
#define TAG_PATH "/Test album/Stereo/01. First.dsf"

static const iso_track_t s_tracks[] = {
    {.pause = PAUSE, .frames = FRAMES, .title = "First"},
    {.frames = 17, .title = "Second/part: two", .performer = "Somebody"},
    {.frames = 1},
};

typedef struct {
    iso_disc_t disc;
    iso_image_t image;
    sacd_vfs_ctx_t *ctx;
    sa_tpool *pool;
} fixture_t;

static void remove_files(void)
{
    remove(ISO_PATH);
    remove(SIDECAR_PATH);
    remove(SIDECAR_PATH ".bad1");
    remove(SIDECAR_PATH ".bad2");
}

static int setup(void **state)
{
    fixture_t *f = calloc(1, sizeof(*f));

    remove_files();
    f->ctx = sacd_vfs_create();
    f->pool = sa_tpool_init(4);
    *state = f;
    return f->ctx && f->pool ? 0 : -1;
}

static int teardown(void **state)
{
    fixture_t *f = *state;

    sacd_vfs_destroy(f->ctx);
    sa_tpool_destroy(f->pool);
    iso_free(&f->image);
    free(f);
    remove_files();
    return 0;
}

static void set_area(iso_area_t *area, int channels, frame_format_t format)
{
    area->channels = channels;
    area->format = format;
    area->tracks = s_tracks;
    area->track_count = 3;
    area->get_frame =
        format == FRAME_FORMAT_DST ? dsf_expected_dst_frame : dsf_expected_dsd_frame;
    area->opaque = area;
}

static void write_image(fixture_t *f)
{
    assert_true(iso_write(&f->image, ISO_PATH, 0, 0));
}

static void build_image(fixture_t *f)
{
    iso_free(&f->image);
    iso_build(&f->disc, &f->image);
    write_image(f);
}

/** Stereo area with the format, optionally a multichannel one. */
static void make_disc(fixture_t *f, frame_format_t format, int multichannel)
{
    iso_default_disc(&f->disc, format);
    set_area(&f->disc.stereo, 2, format);
    if (multichannel) {
        set_area(&f->disc.multichannel, multichannel, FRAME_FORMAT_DST);
    }
    build_image(f);
    assert_int_equal(sacd_vfs_open(f->ctx, ISO_PATH), SACD_VFS_OK);
}

static uint64_t file_size(fixture_t *f, const char *path)
{
    sacd_vfs_entry_t entry;

    assert_int_equal(sacd_vfs_stat(f->ctx, path, &entry), SACD_VFS_OK);
    assert_int_equal(entry.type, SACD_VFS_ENTRY_FILE);
    return entry.size;
}

/** Read a whole file, in pieces of an odd size. */
static uint8_t *read_all(sacd_vfs_file_t *file, size_t *size)
{
    sacd_vfs_file_info_t info;
    uint8_t *data;
    size_t count;

    assert_int_equal(sacd_vfs_file_get_info(file, &info), SACD_VFS_OK);
    data = malloc((size_t)info.total_size + 1);
    assert_non_null(data);
    *size = 0;
    assert_int_equal(sacd_vfs_file_seek(file, 0, SEEK_SET), SACD_VFS_OK);
    while (sacd_vfs_file_read(file, data + *size,
                              SAMIN((size_t)info.total_size + 1 - *size, 40961), &count) ==
           SACD_VFS_OK) {
        *size += count;
    }
    assert_int_equal(*size, info.total_size);
    return data;
}

static sacd_vfs_file_t *open_file(fixture_t *f, const char *path, sa_tpool *pool)
{
    sacd_vfs_file_t *file = NULL;

    assert_int_equal(sacd_vfs_file_open_mt(f->ctx, path, pool, &file), SACD_VFS_OK);
    assert_non_null(file);
    return file;
}

/** Compare a track with the reference; the tag is taken from the API. */
static void check_track(fixture_t *f, const char *path, sacd_vfs_area_t area, int number,
                        int channels, uint32_t first, uint32_t frames,
                        bool (*is_silent)(uint32_t), sa_tpool *pool)
{
    sacd_vfs_file_t *file = open_file(f, path, pool);
    dsf_expected_t expected;
    uint8_t *tag, *data;
    size_t tag_size, size;

    assert_int_equal(sacd_vfs_get_id3_tag(f->ctx, area, (uint8_t)number, &tag, &tag_size),
                     SACD_VFS_OK);
    dsf_expected_build(&expected, channels, first, frames, is_silent, tag, tag_size);
    data = read_all(file, &size);
    assert_int_equal(size, expected.size);
    assert_int_equal(size, file_size(f, path));
    assert_memory_equal(data, expected.data, size);

    free(data);
    sa_free(tag);
    dsf_expected_free(&expected);
    assert_int_equal(sacd_vfs_file_close(file), SACD_VFS_OK);
}

/* =============================================================================
 * Directories
 * ===========================================================================*/

typedef struct {
    char names[300][SACD_VFS_MAX_FILENAME];
    uint64_t sizes[300];
    int count;
    int limit;
} names_t;

static int collect(const sacd_vfs_entry_t *entry, void *userdata)
{
    names_t *names = userdata;

    if (names->limit && names->count == names->limit) {
        return 1;
    }
    strcpy(names->names[names->count], entry->name);
    names->sizes[names->count++] = entry->size;
    return 0;
}

static void list(fixture_t *f, const char *path, names_t *names)
{
    int count;

    memset(names, 0, sizeof(*names));
    count = sacd_vfs_readdir(f->ctx, path, collect, names);
    assert_int_equal(count, names->count);
}

static void test_directories(void **state)
{
    fixture_t *f = *state;
    static names_t names;
    sacd_vfs_entry_t entry;

    make_disc(f, FRAME_FORMAT_DSD_3_IN_14, 5);

    list(f, "/", &names);
    assert_int_equal(names.count, 1);
    assert_string_equal(names.names[0], "Test album");
    list(f, "/Test album", &names);
    assert_int_equal(names.count, 2);
    assert_string_equal(names.names[0], "Stereo");
    assert_string_equal(names.names[1], "Multi-channel");
    list(f, "/Test album/Stereo/", &names);
    assert_int_equal(names.count, 3);
    assert_string_equal(names.names[0], "01. First.dsf");
    assert_string_equal(names.names[1], "02. Second_part_ two.dsf");
    assert_string_equal(names.names[2], "03. Track 03.dsf");
    for (int i = 0; i < names.count; i++) {
        char path[600];

        snprintf(path, sizeof(path), "/Test album/Stereo/%s", names.names[i]);
        assert_int_equal(file_size(f, path), names.sizes[i]);
    }

    memset(&names, 0, sizeof(names));
    names.limit = 1;
    assert_int_equal(sacd_vfs_readdir(f->ctx, "/Test album/Stereo", collect, &names), 1);

    assert_int_equal(sacd_vfs_stat(f->ctx, "/", &entry), SACD_VFS_OK);
    assert_int_equal(entry.type, SACD_VFS_ENTRY_DIRECTORY);
    assert_int_equal(sacd_vfs_stat(f->ctx, "/Test album/Multi-channel", &entry), SACD_VFS_OK);
    assert_int_equal(entry.type, SACD_VFS_ENTRY_DIRECTORY);
}

static void test_only_exact_paths_exist(void **state)
{
    fixture_t *f = *state;
    static const char *const wrong[] = {
        "/Test", "/Test album2", "/Test album/Stere", "/Test album/Stereo2",
        "/Test album/Stereo/01. Other.dsf", "/Test album/Stereo/01.", "/Test album/Stereo/01. First",
        "/Stereo/01. First.dsf", TAG_PATH "/x",
        "/Test album/Multi-channel",    /* Not on this disc */
    };
    sacd_vfs_entry_t entry;
    sacd_vfs_file_t *file;

    make_disc(f, FRAME_FORMAT_DSD_3_IN_16, 0);
    for (size_t i = 0; i < sizeof(wrong) / sizeof(wrong[0]); i++) {
        assert_int_equal(sacd_vfs_stat(f->ctx, wrong[i], &entry), SACD_VFS_ERROR_NOT_FOUND);
        assert_int_equal(sacd_vfs_file_open(f->ctx, wrong[i], &file), SACD_VFS_ERROR_NOT_FOUND);
        assert_null(file);
    }
    assert_int_equal(sacd_vfs_file_open(f->ctx, "/Test album/Stereo", &file),
                     SACD_VFS_ERROR_NOT_FOUND);
}

static void test_album_with_the_name_of_an_area(void **state)
{
    fixture_t *f = *state;

    iso_default_disc(&f->disc, FRAME_FORMAT_DSD_3_IN_14);
    set_area(&f->disc.stereo, 2, FRAME_FORMAT_DSD_3_IN_14);
    set_area(&f->disc.multichannel, 6, FRAME_FORMAT_DST);
    f->disc.album_title = "Stereo";
    build_image(f);
    assert_int_equal(sacd_vfs_open(f->ctx, ISO_PATH), SACD_VFS_OK);
    check_track(f, "/Stereo/Multi-channel/02. Second_part_ two.dsf", SACD_VFS_AREA_MULTICHANNEL, 2,
                6, PAUSE + FRAMES, 17, NULL, f->pool);
}

static void test_hidden_area(void **state)
{
    fixture_t *f = *state;
    static names_t names;
    sacd_vfs_entry_t entry;

    make_disc(f, FRAME_FORMAT_DSD_3_IN_14, 6);
    assert_int_equal(sacd_vfs_set_area_visibility(f->ctx, SACD_VFS_AREA_MULTICHANNEL, false),
                     SACD_VFS_OK);
    assert_false(sacd_vfs_get_area_visibility(f->ctx, SACD_VFS_AREA_MULTICHANNEL));
    assert_true(sacd_vfs_get_area_visibility(f->ctx, SACD_VFS_AREA_STEREO));
    assert_false(sacd_vfs_should_show_area(f->ctx, SACD_VFS_AREA_MULTICHANNEL));
    assert_true(sacd_vfs_should_show_area(f->ctx, SACD_VFS_AREA_STEREO));
    list(f, "/Test album", &names);
    assert_int_equal(names.count, 1);
    assert_int_equal(sacd_vfs_stat(f->ctx, "/Test album/Multi-channel", &entry),
                     SACD_VFS_ERROR_NOT_FOUND);

    /* The only area of a disc is always shown */
    memset(&f->disc.multichannel, 0, sizeof(f->disc.multichannel));
    build_image(f);
    assert_int_equal(sacd_vfs_set_area_visibility(f->ctx, SACD_VFS_AREA_STEREO, false),
                     SACD_VFS_OK);
    assert_int_equal(sacd_vfs_open(f->ctx, ISO_PATH), SACD_VFS_OK);
    list(f, "/Test album", &names);
    assert_int_equal(names.count, 1);
    assert_string_equal(names.names[0], "Stereo");
    assert_false(sacd_vfs_get_area_visibility(f->ctx, SACD_VFS_AREA_STEREO));
    assert_true(sacd_vfs_should_show_area(f->ctx, SACD_VFS_AREA_STEREO));
}

static void test_long_title_keeps_extension(void **state)
{
    fixture_t *f = *state;
    static names_t names;
    char title[401];
    iso_track_t track = {.frames = 1, .title = title};
    size_t length;

    /* Two bytes each in UTF-8 */
    memset(title, 0xE9, sizeof(title) - 1);
    title[sizeof(title) - 1] = '\0';
    make_disc(f, FRAME_FORMAT_DSD_3_IN_14, 0);
    f->disc.stereo.tracks = &track;
    f->disc.stereo.track_count = 1;
    build_image(f);
    assert_int_equal(sacd_vfs_refresh(f->ctx), SACD_VFS_OK);

    list(f, "/Test album/Stereo", &names);
    length = strlen(names.names[0]);
    assert_true(length > 240 && length < 256);
    assert_string_equal(names.names[0] + length - 4, ".dsf");
    assert_memory_equal(names.names[0] + length - 6, "\xC3\xA9", 2);
}

static void test_255_tracks(void **state)
{
    fixture_t *f = *state;
    static iso_track_t tracks[255];
    static names_t names;

    for (int i = 0; i < 255; i++) {
        tracks[i].frames = 1;
    }
    iso_default_disc(&f->disc, FRAME_FORMAT_DSD_3_IN_14);
    set_area(&f->disc.stereo, 2, FRAME_FORMAT_DSD_3_IN_14);
    f->disc.stereo.tracks = tracks;
    f->disc.stereo.track_count = 255;
    build_image(f);
    assert_int_equal(sacd_vfs_open(f->ctx, ISO_PATH), SACD_VFS_OK);
    list(f, "/Test album/Stereo", &names);
    assert_int_equal(names.count, 255);
    check_track(f, "/Test album/Stereo/255. Track 255.dsf", SACD_VFS_AREA_STEREO, 255, 2, 254, 1,
                NULL, NULL);
}

/* =============================================================================
 * Audio
 * ===========================================================================*/

static void check_long_track(fixture_t *f, frame_format_t format)
{
    static const iso_track_t track = {.pause = PAUSE, .frames = LONG_FRAMES, .title = "First"};

    iso_default_disc(&f->disc, format);
    set_area(&f->disc.stereo, 2, format);
    f->disc.stereo.tracks = &track;
    f->disc.stereo.track_count = 1;
    build_image(f);
    assert_int_equal(sacd_vfs_open(f->ctx, ISO_PATH), SACD_VFS_OK);
    check_track(f, TAG_PATH, SACD_VFS_AREA_STEREO, 1, 2, PAUSE, LONG_FRAMES, NULL, f->pool);
}

static void test_long_tracks(void **state)
{
    check_long_track(*state, FRAME_FORMAT_DSD_3_IN_14);
    check_long_track(*state, FRAME_FORMAT_DST);
}

static void test_previous_frame_is_not_decoded_again(void **state)
{
    fixture_t *f = *state;
    const vfs_audio_source_t source = {
        .iso_path = ISO_PATH,
        .area = SACD_VFS_AREA_STEREO,
        .track_number = 1,
        .first_frame = PAUSE,
        .frame_count = LONG_FRAMES,
        .channels = 2,
        .frame_format = SACD_VFS_FRAME_DST,
    };
    uint8_t expected[2 * SACD_FRAME_SIZE_64];
    const uint8_t *previous = NULL;
    vfs_audio_t *audio;

    check_long_track(f, FRAME_FORMAT_DST);
    assert_int_equal(vfs_audio_open(&source, f->pool, &audio), SACD_VFS_OK);
    for (uint32_t i = 0; i < source.frame_count; i++) {
        const uint8_t *frame = vfs_audio_get_frame(audio, i);

        assert_non_null(frame);
        if (i > 0) {
            /* Still there after a new window was loaded */
            dsf_expected_signal(2, PAUSE + i - 1, expected);
            assert_memory_equal(previous, expected, sizeof(expected));
            assert_ptr_equal(vfs_audio_get_frame(audio, i - 1), previous);
        }
        dsf_expected_signal(2, PAUSE + i, expected);
        assert_memory_equal(frame, expected, sizeof(expected));
        previous = frame;
    }
    vfs_audio_close(audio);
}

static void test_dst_tracks(void **state)
{
    fixture_t *f = *state;

    make_disc(f, FRAME_FORMAT_DST, 6);
    check_track(f, TAG_PATH, SACD_VFS_AREA_STEREO, 1, 2, PAUSE, FRAMES, NULL, f->pool);
    check_track(f, "/Test album/Stereo/02. Second_part_ two.dsf", SACD_VFS_AREA_STEREO, 2, 2,
                PAUSE + FRAMES, 17, NULL, NULL);
    check_track(f, "/Test album/Multi-channel/02. Second_part_ two.dsf",
                SACD_VFS_AREA_MULTICHANNEL, 2, 6, PAUSE + FRAMES, 17, NULL, f->pool);
}

typedef struct {
    sacd_vfs_file_t *file;
    const uint8_t *data;
    size_t size;
    unsigned int seed;
    int rounds;
    int failures;
} reader_t;

static int read_randomly(void *arg)
{
    reader_t *r = arg;
    uint8_t *buffer = malloc(200000);
    unsigned int state = r->seed;
    size_t offset = 0;

    for (int i = 0; i < r->rounds; i++) {
        size_t size, count, expected;

        state = state * 1103515245u + 12345u;
        size = (state >> 8) % 200000;
        if (state >> 30) {      /* Go on after the last read in one of four cases */
            offset = (size_t)(state >> 4) % (r->size + 1000);
        }
        expected = offset < r->size ? SAMIN(size, r->size - offset) : 0;
        if (sacd_vfs_file_pread(r->file, buffer, size, offset, &count) != SACD_VFS_OK ||
            count != expected || memcmp(buffer, r->data + SAMIN(offset, r->size), count) != 0) {
            r->failures++;
        }
        offset += size;
    }
    free(buffer);
    return 0;
}

static void check_parallel_reads(fixture_t *f, frame_format_t format, int rounds)
{
    sacd_vfs_file_t *files[2];
    reader_t readers[8];
    thrd_t threads[8];
    uint8_t *data;
    size_t size;

    make_disc(f, format, 0);
    files[0] = open_file(f, TAG_PATH, f->pool);
    files[1] = open_file(f, TAG_PATH, f->pool);
    data = read_all(files[0], &size);
    for (int i = 0; i < 8; i++) {
        readers[i] = (reader_t){files[i % 2], data, size, (unsigned int)i * 7919u + 1, rounds, 0};
        assert_int_equal(thrd_create(&threads[i], read_randomly, &readers[i]), thrd_success);
    }
    for (int i = 0; i < 8; i++) {
        thrd_join(threads[i], NULL);
        assert_int_equal(readers[i].failures, 0);
    }
    sacd_vfs_file_close(files[0]);
    sacd_vfs_file_close(files[1]);
    free(data);
}

static uint32_t s_silent_first, s_silent_last;

static bool is_silent(uint32_t frame)
{
    return frame >= s_silent_first && frame <= s_silent_last;
}

/** Frames of the area that need a sector, found with libsacd. */
static void find_frames_of_sector(uint32_t lsn, uint32_t *first, uint32_t *last)
{
    sacd_t *reader = sacd_create();
    uint32_t total = 0;

    *first = UINT32_MAX;
    assert_int_equal(sacd_init(reader, ISO_PATH, 1, 1), SACD_OK);
    assert_int_equal(sacd_select_channel_type(reader, TWO_CHANNEL), SACD_OK);
    sacd_get_total_area_play_time(reader, &total);
    for (uint32_t frame = 0; frame < total; frame++) {
        uint32_t start;
        int count;

        assert_int_equal(sacd_get_frame_sector_range(reader, frame, &start, &count), SACD_OK);
        if (lsn >= start && lsn < start + (uint32_t)count) {
            *first = SAMIN(*first, frame);
            *last = frame;
        }
    }
    sacd_destroy(reader);
    assert_true(*first != UINT32_MAX);
}

static void test_damage_silences_only_its_frames(void **state)
{
    fixture_t *f = *state;
    uint32_t lsn;

    make_disc(f, FRAME_FORMAT_DST, 0);
    lsn = (f->image.stereo.audio_start + f->image.stereo.audio_end) / 2;
    find_frames_of_sector(lsn, &s_silent_first, &s_silent_last);
    memset(iso_sector(&f->image, lsn), 0, ISO_SECTOR);
    write_image(f);
    assert_int_equal(sacd_vfs_refresh(f->ctx), SACD_VFS_OK);
    check_track(f, TAG_PATH, SACD_VFS_AREA_STEREO, 1, 2, PAUSE, FRAMES, is_silent, f->pool);
}

static void test_undecodable_frame_is_silent(void **state)
{
    fixture_t *f = *state;
    uint32_t lsn;
    sacd_vfs_file_t *file;
    dsf_expected_t expected;
    uint8_t *data;
    size_t size, different = 0;

    make_disc(f, FRAME_FORMAT_DST, 0);
    lsn = (f->image.stereo.audio_start + f->image.stereo.audio_end) / 2;
    find_frames_of_sector(lsn, &s_silent_first, &s_silent_last);
    /* The packet headers stay valid, the compressed data doesn't */
    memset(iso_sector(&f->image, lsn) + 200, 0xFF, 1000);
    write_image(f);
    assert_int_equal(sacd_vfs_refresh(f->ctx), SACD_VFS_OK);

    file = open_file(f, TAG_PATH, f->pool);
    data = read_all(file, &size);
    dsf_expected_build(&expected, 2, PAUSE, FRAMES, NULL, NULL, 0);
    for (size_t i = 92; i < expected.size; i++) {
        const size_t in_channel = (i - 92) / 8192 * 4096 + (i - 92) % 4096;
        const uint32_t frame = PAUSE + (uint32_t)(in_channel / SACD_FRAME_SIZE_64);

        if (data[i] != expected.data[i]) {
            assert_true(is_silent(frame));
            different++;
        }
    }
    assert_true(different > 0);
    free(data);
    dsf_expected_free(&expected);
    sacd_vfs_file_close(file);
}

static void test_truncated_image_ends_in_silence(void **state)
{
    fixture_t *f = *state;
    uint32_t last;

    make_disc(f, FRAME_FORMAT_DSD_3_IN_16, 0);
    f->image.sectors = f->image.stereo.audio_start + 100;
    find_frames_of_sector(f->image.sectors, &s_silent_first, &last);
    s_silent_last = UINT32_MAX;
    write_image(f);
    assert_int_equal(sacd_vfs_refresh(f->ctx), SACD_VFS_OK);
    check_track(f, TAG_PATH, SACD_VFS_AREA_STEREO, 1, 2, PAUSE, FRAMES, is_silent, f->pool);
}

static void test_track_longer_than_its_area(void **state)
{
    enum { AREA_FRAMES = PAUSE + FRAMES + 7 };
    fixture_t *f = *state;

    make_disc(f, FRAME_FORMAT_DSD_3_IN_14, 0);
    for (int i = 0; i < 2; i++) {
        area_data_t *toc = (area_data_t *)iso_sector(&f->image, f->image.stereo.toc[i]);

        toc->total_area_play_time.minutes = 0;
        toc->total_area_play_time.seconds = AREA_FRAMES / SACD_FRAMES_PER_SEC;
        toc->total_area_play_time.frames = AREA_FRAMES % SACD_FRAMES_PER_SEC;
    }
    write_image(f);
    assert_int_equal(sacd_vfs_refresh(f->ctx), SACD_VFS_OK);
    s_silent_first = AREA_FRAMES;
    s_silent_last = UINT32_MAX;
    check_track(f, "/Test album/Stereo/02. Second_part_ two.dsf", SACD_VFS_AREA_STEREO, 2, 2,
                PAUSE + FRAMES, 17, is_silent, f->pool);
}

static void test_seek(void **state)
{
    fixture_t *f = *state;
    sacd_vfs_file_t *file;
    sacd_vfs_file_info_t info;
    uint64_t position;
    uint8_t byte;
    size_t count;

    make_disc(f, FRAME_FORMAT_DSD_3_IN_14, 0);
    file = open_file(f, TAG_PATH, NULL);
    assert_int_equal(sacd_vfs_file_get_info(file, &info), SACD_VFS_OK);
    assert_int_equal(info.sample_count, (uint64_t)FRAMES * SACD_FRAME_SIZE_64 * 8);

    assert_int_equal(sacd_vfs_file_seek(file, -1, SEEK_SET), SACD_VFS_ERROR_SEEK);
    assert_int_equal(sacd_vfs_file_seek(file, 100, SEEK_SET), SACD_VFS_OK);
    assert_int_equal(sacd_vfs_file_seek(file, -30, SEEK_CUR), SACD_VFS_OK);
    assert_int_equal(sacd_vfs_file_seek(file, INT64_MAX, SEEK_CUR), SACD_VFS_ERROR_SEEK);
    assert_int_equal(sacd_vfs_file_tell(file, &position), SACD_VFS_OK);
    assert_int_equal(position, 70);
    assert_int_equal(sacd_vfs_file_seek(file, -1, SEEK_END), SACD_VFS_OK);
    assert_int_equal(sacd_vfs_file_read(file, &byte, 1, &count), SACD_VFS_OK);
    assert_int_equal(sacd_vfs_file_read(file, &byte, 1, &count), SACD_VFS_ERROR_EOF);
    assert_int_equal(sacd_vfs_file_tell(file, &position), SACD_VFS_OK);
    assert_int_equal(position, info.total_size);
    sacd_vfs_file_close(file);
}

#ifndef _WIN32 /* An open file cannot be renamed there */
static void test_image_replaced_while_open(void **state)
{
    fixture_t *f = *state;
    sacd_vfs_file_t *used, *unused;
    uint8_t *before, *after;
    uint8_t buffer[1000];
    size_t size, count;

    make_disc(f, FRAME_FORMAT_DSD_3_IN_14, 0);
    used = open_file(f, TAG_PATH, NULL);
    unused = open_file(f, TAG_PATH, NULL);
    before = read_all(used, &size);

    /* As a program does that replaces a file: write another one and rename it */
    assert_int_equal(rename(ISO_PATH, "old.iso"), 0);
    f->disc.album_title = "Other album";
    build_image(f);
    remove("old.iso");
    assert_int_equal(sacd_vfs_refresh(f->ctx), SACD_VFS_OK);

    after = read_all(used, &count);
    assert_int_equal(count, size);
    assert_memory_equal(before, after, size);
    /* Its frame numbers are of a disc that is gone */
    assert_int_equal(sacd_vfs_file_pread(unused, buffer, sizeof(buffer), 0, &count),
                     SACD_VFS_ERROR_IO);

    sacd_vfs_file_close(used);
    sacd_vfs_file_close(unused);
    free(before);
    free(after);
    used = open_file(f, "/Other album/Stereo/01. First.dsf", NULL);
    sacd_vfs_file_close(used);
}
#endif

static void test_image_comes_and_goes(void **state)
{
    fixture_t *f = *state;
    sacd_vfs_entry_t entry;
    FILE *fp;

    assert_int_equal(sacd_vfs_open(f->ctx, ISO_PATH), SACD_VFS_ERROR_NOT_FOUND);
    fp = fopen(ISO_PATH, "wb");
    assert_non_null(fp);
    fputs("not a disc", fp);
    fclose(fp);
    assert_int_not_equal(sacd_vfs_refresh(f->ctx), SACD_VFS_OK);
    assert_int_equal(sacd_vfs_stat(f->ctx, "/", &entry), SACD_VFS_ERROR_NOT_OPEN);
    make_disc(f, FRAME_FORMAT_DSD_3_IN_14, 0);
    assert_int_equal(sacd_vfs_stat(f->ctx, TAG_PATH, &entry), SACD_VFS_OK);
    remove(ISO_PATH);
    assert_int_equal(sacd_vfs_refresh(f->ctx), SACD_VFS_ERROR_NOT_FOUND);
    assert_int_equal(sacd_vfs_stat(f->ctx, TAG_PATH, &entry), SACD_VFS_ERROR_NOT_OPEN);
}

static void test_parallel_reads(void **state)
{
    check_parallel_reads(*state, FRAME_FORMAT_DSD_3_IN_14, 100);
    check_parallel_reads(*state, FRAME_FORMAT_DST, 3);
}

/* =============================================================================
 * Tags
 * ===========================================================================*/

static void assert_tag(sacd_vfs_ctx_t *ctx, int number, const void *tag, size_t size)
{
    uint8_t *data;
    size_t data_size;

    assert_int_equal(
        sacd_vfs_get_id3_tag(ctx, SACD_VFS_AREA_STEREO, (uint8_t)number, &data, &data_size),
        SACD_VFS_OK);
    assert_int_equal(data_size, size);
    if (size) {
        assert_memory_equal(data, tag, size);
    }
    sa_free(data);
}

/** Check a tag also as a new process would see it. */
static void assert_saved_tag(fixture_t *f, int number, const void *tag, size_t size)
{
    sacd_vfs_ctx_t *other = sacd_vfs_create();

    assert_tag(f->ctx, number, tag, size);
    assert_int_equal(sacd_vfs_open(other, ISO_PATH), SACD_VFS_OK);
    assert_tag(other, number, tag, size);
    sacd_vfs_destroy(other);
}

static void test_tag_of_the_disc(void **state)
{
    fixture_t *f = *state;
    uint8_t *tag;
    size_t size;
    bool found = false;

    make_disc(f, FRAME_FORMAT_DSD_3_IN_14, 0);
    assert_int_equal(sacd_vfs_get_id3_tag(f->ctx, SACD_VFS_AREA_STEREO, 2, &tag, &size),
                     SACD_VFS_OK);
    assert_memory_equal(tag, "ID3\4", 4);
    for (size_t i = 0; i + 8 < size; i++) {
        found |= memcmp(tag + i, "Somebody", 8) == 0;
    }
    assert_true(found);
    sa_free(tag);
}

/* The order in which the mutagen library writes: tag, size of the file, header */
static void test_tag_editor(void **state)
{
    fixture_t *f = *state;
    sacd_vfs_file_t *file;
    sacd_vfs_file_info_t info;
    dsf_expected_t expected;
    uint8_t *data;
    uint8_t *tag = malloc(3000000);
    size_t size;

    make_disc(f, FRAME_FORMAT_DSD_3_IN_14, 0);
    for (size_t i = 0; i < 3000000; i++) {
        tag[i] = (uint8_t)(i * 31 >> 3);
    }
    for (int round = 0; round < 2; round++) {
        const size_t tag_size = round == 0 ? 3000000 : 50;

        file = open_file(f, TAG_PATH, NULL);
        assert_int_equal(sacd_vfs_file_get_info(file, &info), SACD_VFS_OK);
        for (size_t done = 0; done < tag_size; done += 65536) {
            assert_int_equal(sacd_vfs_file_write(file, tag + done, SAMIN(tag_size - done, 65536),
                                                 info.metadata_offset + done),
                             SACD_VFS_OK);
        }
        assert_int_equal(sacd_vfs_file_truncate(file, info.metadata_offset + tag_size),
                         SACD_VFS_OK);
        assert_int_equal(sacd_vfs_file_write(file, tag, 28, 0), SACD_VFS_OK);

        /* The same handle sees the change before it is saved, with a valid header */
        dsf_expected_build(&expected, 2, PAUSE, FRAMES, NULL, tag, tag_size);
        data = read_all(file, &size);
        assert_int_equal(size, expected.size);
        assert_memory_equal(data, expected.data, size);
        free(data);
        dsf_expected_free(&expected);

        assert_int_equal(sacd_vfs_file_close(file), SACD_VFS_OK);
        assert_int_equal(file_size(f, TAG_PATH), info.metadata_offset + tag_size);
        assert_saved_tag(f, 1, tag, tag_size);
    }
    free(tag);
}

static void test_partial_write_keeps_the_rest_of_the_tag(void **state)
{
    fixture_t *f = *state;
    sacd_vfs_file_t *file;
    sacd_vfs_file_info_t info;
    uint8_t *tag;
    size_t size;

    make_disc(f, FRAME_FORMAT_DSD_3_IN_14, 0);
    assert_int_equal(sacd_vfs_get_id3_tag(f->ctx, SACD_VFS_AREA_STEREO, 1, &tag, &size),
                     SACD_VFS_OK);
    file = open_file(f, TAG_PATH, NULL);
    sacd_vfs_file_get_info(file, &info);
    assert_int_equal(sacd_vfs_file_write(file, (const uint8_t *)"abc", 3,
                                         info.metadata_offset + 20), SACD_VFS_OK);
    /* Starts in the audio, which stays as it is */
    assert_int_equal(sacd_vfs_file_write(file, (const uint8_t *)"__ID3", 5,
                                         info.metadata_offset - 2), SACD_VFS_OK);
    assert_int_equal(sacd_vfs_file_close(file), SACD_VFS_OK);
    memcpy(tag + 20, "abc", 3);
    assert_saved_tag(f, 1, tag, size);
    sa_free(tag);
    check_track(f, TAG_PATH, SACD_VFS_AREA_STEREO, 1, 2, PAUSE, FRAMES, NULL, NULL);
}

static void test_removed_tag(void **state)
{
    fixture_t *f = *state;
    sacd_vfs_file_t *file;

    make_disc(f, FRAME_FORMAT_DSD_3_IN_14, 0);
    file = open_file(f, TAG_PATH, NULL);
    assert_int_equal(sacd_vfs_file_truncate(file, 0), SACD_VFS_OK);
    assert_int_equal(sacd_vfs_file_close(file), SACD_VFS_OK);
    assert_saved_tag(f, 1, NULL, 0);
    check_track(f, TAG_PATH, SACD_VFS_AREA_STEREO, 1, 2, PAUSE, FRAMES, NULL, NULL);
}

static void test_set_and_clear(void **state)
{
    fixture_t *f = *state;
    uint8_t *original;
    size_t size;

    make_disc(f, FRAME_FORMAT_DSD_3_IN_14, 6);
    assert_int_equal(sacd_vfs_get_id3_tag(f->ctx, SACD_VFS_AREA_STEREO, 2, &original, &size),
                     SACD_VFS_OK);
    assert_false(sacd_vfs_has_unsaved_id3_changes(f->ctx));
    assert_int_equal(sacd_vfs_set_id3_overlay(f->ctx, SACD_VFS_AREA_STEREO, 2,
                                              (const uint8_t *)"one", 3), SACD_VFS_OK);
    assert_int_equal(sacd_vfs_set_id3_overlay(f->ctx, SACD_VFS_AREA_MULTICHANNEL, 3,
                                              (const uint8_t *)"three", 5), SACD_VFS_OK);
    assert_true(sacd_vfs_has_unsaved_id3_changes(f->ctx));
    assert_false(sa_file_exists(SIDECAR_PATH));
    assert_int_equal(sacd_vfs_save_id3_overlay(f->ctx), SACD_VFS_OK);
    assert_false(sacd_vfs_has_unsaved_id3_changes(f->ctx));
    assert_saved_tag(f, 2, "one", 3);

    assert_int_equal(sacd_vfs_clear_id3_overlay(f->ctx, SACD_VFS_AREA_STEREO, 2), SACD_VFS_OK);
    assert_int_equal(sacd_vfs_save_id3_overlay(f->ctx), SACD_VFS_OK);
    assert_saved_tag(f, 2, original, size);
    assert_true(sa_file_exists(SIDECAR_PATH));
    assert_int_equal(sacd_vfs_clear_id3_overlay(f->ctx, SACD_VFS_AREA_MULTICHANNEL, 3),
                     SACD_VFS_OK);
    assert_int_equal(sacd_vfs_save_id3_overlay(f->ctx), SACD_VFS_OK);
    assert_false(sa_file_exists(SIDECAR_PATH));
    sa_free(original);
}

static void write_sidecar(const char *text)
{
    FILE *fp = fopen(SIDECAR_PATH, "wb");

    assert_non_null(fp);
    fputs(text, fp);
    fclose(fp);
}

static const char s_sidecar[] =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<SacdId3Overlay version=\"1.0\" iso=\"x\">\n"
    "  <Area type=\"stereo\">\n    <Track number=\"2\">\n      <Id3>\n        SUQz\n"
    "      </Id3>\n    </Track>\n  </Area>\n</SacdId3Overlay>\n";

static void test_sidecar_changed_by_others(void **state)
{
    fixture_t *f = *state;
    sacd_vfs_file_t *file;
    sacd_vfs_file_info_t info;

    make_disc(f, FRAME_FORMAT_DSD_3_IN_14, 0);
    file = open_file(f, TAG_PATH, NULL);
    sacd_vfs_file_get_info(file, &info);
    assert_int_equal(sacd_vfs_file_write(file, (const uint8_t *)"new", 3, info.metadata_offset),
                     SACD_VFS_OK);
    assert_int_equal(sacd_vfs_file_truncate(file, info.metadata_offset + 3), SACD_VFS_OK);

    write_sidecar(s_sidecar);
    assert_int_equal(sacd_vfs_refresh(f->ctx), SACD_VFS_OK);
    assert_tag(f->ctx, 2, "ID3", 3);

    /* Saving this track must keep the other one, also without a refresh in between */
    remove(SIDECAR_PATH);
    assert_int_equal(sacd_vfs_refresh(f->ctx), SACD_VFS_OK);
    write_sidecar(s_sidecar);
    assert_int_equal(sacd_vfs_file_close(file), SACD_VFS_OK);
    assert_saved_tag(f, 1, "new", 3);
    assert_saved_tag(f, 2, "ID3", 3);
}

static void test_damaged_sidecar_is_kept(void **state)
{
    fixture_t *f = *state;
    char *damaged = strdup(s_sidecar);
    char buffer[1000] = {0};
    FILE *fp;

    /* One good track and one that isn't on the disc */
    memcpy(strstr(damaged, "stereo"), "Stereo", 6);
    make_disc(f, FRAME_FORMAT_DSD_3_IN_14, 0);
    for (int i = 1; i <= 2; i++) {
        char kept[50];

        write_sidecar(i == 1 ? damaged : "<SacdId3Overlay");
        assert_int_equal(sacd_vfs_refresh(f->ctx), SACD_VFS_OK);
        assert_int_equal(sacd_vfs_set_id3_overlay(f->ctx, SACD_VFS_AREA_STEREO, 1,
                                                  (const uint8_t *)"new", 3), SACD_VFS_OK);
        assert_int_equal(sacd_vfs_save_id3_overlay(f->ctx), SACD_VFS_OK);
        assert_saved_tag(f, 1, "new", 3);
        snprintf(kept, sizeof(kept), "%s.bad%d", SIDECAR_PATH, i);
        assert_true(sa_file_exists(kept));
    }
    fp = fopen(SIDECAR_PATH ".bad1", "rb");
    assert_non_null(fp);
    assert_int_equal(fread(buffer, 1, sizeof(buffer) - 1, fp), strlen(damaged));
    fclose(fp);
    assert_string_equal(buffer, damaged);
    free(damaged);
}

static void test_failed_save_is_reported(void **state)
{
    fixture_t *f = *state;
    sacd_vfs_file_t *file;
    sacd_vfs_file_info_t info;
    uint8_t *original;
    size_t size;

    make_disc(f, FRAME_FORMAT_DSD_3_IN_14, 0);
    assert_int_equal(sacd_vfs_get_id3_tag(f->ctx, SACD_VFS_AREA_STEREO, 1, &original, &size),
                     SACD_VFS_OK);
    file = open_file(f, TAG_PATH, NULL);
    sacd_vfs_file_get_info(file, &info);
    assert_int_equal(sacd_vfs_file_write(file, (const uint8_t *)"new", 3, info.metadata_offset),
                     SACD_VFS_OK);

    /* A directory in the way makes writing fail for any user */
    assert_int_equal(sa_mkdir_p(SIDECAR_PATH ".tmp", NULL, 0755), 0);
    assert_int_equal(sacd_vfs_file_flush(file), SACD_VFS_ERROR_IO);
    assert_saved_tag(f, 1, original, size);
    assert_int_equal(remove_directory(SIDECAR_PATH ".tmp"), 0);

    /* The change is still there for the next try */
    assert_int_equal(sacd_vfs_file_close(file), SACD_VFS_OK);
    memcpy(original, "new", 3);
    assert_saved_tag(f, 1, original, size);
    sa_free(original);
}

static void set_tag(sacd_vfs_ctx_t *ctx, int number, const char *tag)
{
    assert_int_equal(sacd_vfs_set_id3_overlay(ctx, SACD_VFS_AREA_STEREO, (uint8_t)number,
                                              (const uint8_t *)tag, strlen(tag)), SACD_VFS_OK);
}

static void test_cut_off_sidecar_is_kept(void **state)
{
    fixture_t *f = *state;
    char *cut = strdup(s_sidecar);

    /* Ends after a complete track */
    strstr(cut, "</Track>\n")[9] = '\0';
    make_disc(f, FRAME_FORMAT_DSD_3_IN_14, 0);
    write_sidecar(cut);
    set_tag(f->ctx, 1, "new");
    assert_int_equal(sacd_vfs_save_id3_overlay(f->ctx), SACD_VFS_OK);
    assert_saved_tag(f, 1, "new", 3);
    assert_true(sa_file_exists(SIDECAR_PATH ".bad1"));
    free(cut);
}

static void test_failed_save_after_a_damaged_sidecar(void **state)
{
    fixture_t *f = *state;
    char damaged[sizeof(s_sidecar) + 20];

    /* Track 2 can be read, the second area is unknown */
    strcpy(damaged, s_sidecar);
    strcpy(strstr(damaged, "</SacdId3Overlay>"), "<Area type=\"x\"/></SacdId3Overlay>");
    make_disc(f, FRAME_FORMAT_DSD_3_IN_14, 0);
    write_sidecar(damaged);
    set_tag(f->ctx, 1, "new");
    assert_int_equal(sa_mkdir_p(SIDECAR_PATH ".tmp", NULL, 0755), 0);
    assert_int_equal(sacd_vfs_save_id3_overlay(f->ctx), SACD_VFS_ERROR_IO);
    assert_true(sacd_vfs_has_unsaved_id3_changes(f->ctx));
    assert_int_equal(remove_directory(SIDECAR_PATH ".tmp"), 0);

    assert_int_equal(sacd_vfs_save_id3_overlay(f->ctx), SACD_VFS_OK);
    assert_saved_tag(f, 1, "new", 3);
    assert_saved_tag(f, 2, "ID3", 3);
}

static void test_unsaved_tags_survive_a_changed_image(void **state)
{
    static const iso_track_t other_tracks[] = {{.frames = 30}, {.frames = 17}};
    fixture_t *f = *state;
    uint8_t *original;
    size_t size;

    make_disc(f, FRAME_FORMAT_DSD_3_IN_14, 0);
    assert_int_equal(sacd_vfs_get_id3_tag(f->ctx, SACD_VFS_AREA_STEREO, 2, &original, &size),
                     SACD_VFS_OK);
    set_tag(f->ctx, 2, "saved");
    assert_int_equal(sacd_vfs_save_id3_overlay(f->ctx), SACD_VFS_OK);
    set_tag(f->ctx, 1, "unsaved");
    assert_int_equal(sacd_vfs_clear_id3_overlay(f->ctx, SACD_VFS_AREA_STEREO, 2), SACD_VFS_OK);

    /* Gone, as on a network that is down, and back */
    remove(ISO_PATH);
    assert_int_equal(sacd_vfs_refresh(f->ctx), SACD_VFS_ERROR_NOT_FOUND);
    assert_true(sacd_vfs_has_unsaved_id3_changes(f->ctx));
    write_image(f);
    assert_int_equal(sacd_vfs_refresh(f->ctx), SACD_VFS_OK);
    assert_tag(f->ctx, 1, "unsaved", 7);
    assert_int_equal(sacd_vfs_save_id3_overlay(f->ctx), SACD_VFS_OK);
    assert_saved_tag(f, 1, "unsaved", 7);
    assert_saved_tag(f, 2, original, size);
    sa_free(original);

    /* A tag is not given to a track of another disc */
    set_tag(f->ctx, 1, "again");
    f->disc.stereo.tracks = other_tracks;
    f->disc.stereo.track_count = 2;
    build_image(f);
    assert_int_equal(sacd_vfs_refresh(f->ctx), SACD_VFS_OK);
    assert_false(sacd_vfs_has_unsaved_id3_changes(f->ctx));
}

static void test_two_programs_save_tags(void **state)
{
    fixture_t *f = *state;
    sacd_vfs_ctx_t *other = sacd_vfs_create();

    make_disc(f, FRAME_FORMAT_DSD_3_IN_14, 0);
    assert_int_equal(sacd_vfs_open(other, ISO_PATH), SACD_VFS_OK);
    set_tag(f->ctx, 1, "one");
    set_tag(other, 1, "theirs");
    set_tag(other, 2, "two");
    assert_int_equal(sacd_vfs_save_id3_overlay(other), SACD_VFS_OK);

    assert_int_equal(sacd_vfs_refresh(f->ctx), SACD_VFS_OK);
    assert_tag(f->ctx, 1, "one", 3);
    assert_tag(f->ctx, 2, "two", 3);

    /* Also without a refresh in between */
    set_tag(other, 3, "three");
    assert_int_equal(sacd_vfs_save_id3_overlay(other), SACD_VFS_OK);
    assert_int_equal(sacd_vfs_save_id3_overlay(f->ctx), SACD_VFS_OK);
    assert_saved_tag(f, 1, "one", 3);
    assert_saved_tag(f, 2, "two", 3);
    assert_saved_tag(f, 3, "three", 5);
    sacd_vfs_destroy(other);
}

static void test_times_follow_the_files(void **state)
{
    fixture_t *f = *state;
    sacd_vfs_entry_t first, second;
    struct stat st;

    make_disc(f, FRAME_FORMAT_DSD_3_IN_14, 0);
    assert_int_equal(sa_stat(ISO_PATH, &st), 0);
    assert_int_equal(sacd_vfs_stat(f->ctx, TAG_PATH, &first), SACD_VFS_OK);
    assert_int_equal(first.mtime, st.st_mtime);
    write_sidecar(s_sidecar);
    assert_int_equal(sa_stat(SIDECAR_PATH, &st), 0);
    assert_int_equal(sacd_vfs_refresh(f->ctx), SACD_VFS_OK);
    assert_int_equal(sacd_vfs_stat(f->ctx, "/Test album", &second), SACD_VFS_OK);
    assert_int_equal(second.mtime, st.st_mtime);
}

static void test_wrong_arguments(void **state)
{
    fixture_t *f = *state;
    sacd_vfs_file_t *file = NULL;
    sacd_vfs_entry_t entry;
    uint8_t *tag;
    uint8_t count;
    size_t size;
    char name[8];

    assert_int_equal(sacd_vfs_open(NULL, ISO_PATH), SACD_VFS_ERROR_INVALID_PARAMETER);
    assert_int_equal(sacd_vfs_open(f->ctx, NULL), SACD_VFS_ERROR_INVALID_PARAMETER);
    assert_int_equal(sacd_vfs_refresh(f->ctx), SACD_VFS_ERROR_NOT_OPEN);
    assert_int_equal(sacd_vfs_file_open(f->ctx, "/", &file), SACD_VFS_ERROR_NOT_OPEN);
    assert_int_equal(sacd_vfs_file_close(NULL), SACD_VFS_ERROR_INVALID_PARAMETER);
    assert_int_equal(sacd_vfs_save_id3_overlay(f->ctx), SACD_VFS_ERROR_NOT_OPEN);
    sacd_vfs_destroy(NULL);

    make_disc(f, FRAME_FORMAT_DSD_3_IN_14, 0);
    assert_int_equal(sacd_vfs_get_track_count(f->ctx, (sacd_vfs_area_t)7, &count),
                     SACD_VFS_ERROR_INVALID_PARAMETER);
    assert_int_equal(sacd_vfs_get_id3_tag(f->ctx, SACD_VFS_AREA_STEREO, 0, &tag, &size),
                     SACD_VFS_ERROR_INVALID_PARAMETER);
    assert_int_equal(sacd_vfs_get_id3_tag(f->ctx, SACD_VFS_AREA_STEREO, 4, &tag, &size),
                     SACD_VFS_ERROR_NOT_FOUND);
    assert_int_equal(sacd_vfs_get_track_filename(f->ctx, SACD_VFS_AREA_STEREO, 1, name,
                                                 sizeof(name)), SACD_VFS_OK);
    assert_string_equal(name, "01. Fir");
    assert_int_equal(sacd_vfs_stat(f->ctx, NULL, &entry), SACD_VFS_ERROR_INVALID_PARAMETER);
}

static void test_file_without_room_for_a_disc(void **state)
{
    fixture_t *f = *state;

    make_disc(f, FRAME_FORMAT_DSD_3_IN_14, 0);
    f->image.sectors = 519;
    write_image(f);
    assert_int_equal(sacd_vfs_refresh(f->ctx), SACD_VFS_ERROR_FORMAT);
}

static void test_tag_that_no_header_can_describe(void **state)
{
    fixture_t *f = *state;
    const uint8_t byte = 0;

    make_disc(f, FRAME_FORMAT_DSD_3_IN_14, 0);
    assert_int_equal(sacd_vfs_set_id3_overlay(f->ctx, SACD_VFS_AREA_STEREO, 1, &byte,
                                              ((size_t)1 << 28) + 1), SACD_VFS_ERROR_ACCESS);
    assert_false(sacd_vfs_has_unsaved_id3_changes(f->ctx));
}

#define TEST(name) cmocka_unit_test_setup_teardown(name, setup, teardown)

int main(void)
{
    const struct CMUnitTest tests[] = {
        TEST(test_directories),
        TEST(test_only_exact_paths_exist),
        TEST(test_album_with_the_name_of_an_area),
        TEST(test_hidden_area),
        TEST(test_long_title_keeps_extension),
        TEST(test_255_tracks),
        TEST(test_long_tracks),
        TEST(test_previous_frame_is_not_decoded_again),
        TEST(test_dst_tracks),
        TEST(test_parallel_reads),
        TEST(test_damage_silences_only_its_frames),
        TEST(test_undecodable_frame_is_silent),
        TEST(test_truncated_image_ends_in_silence),
        TEST(test_track_longer_than_its_area),
        TEST(test_seek),
#ifndef _WIN32
        TEST(test_image_replaced_while_open),
#endif
        TEST(test_image_comes_and_goes),
        TEST(test_tag_of_the_disc),
        TEST(test_tag_editor),
        TEST(test_partial_write_keeps_the_rest_of_the_tag),
        TEST(test_removed_tag),
        TEST(test_set_and_clear),
        TEST(test_sidecar_changed_by_others),
        TEST(test_damaged_sidecar_is_kept),
        TEST(test_failed_save_is_reported),
        TEST(test_cut_off_sidecar_is_kept),
        TEST(test_failed_save_after_a_damaged_sidecar),
        TEST(test_unsaved_tags_survive_a_changed_image),
        TEST(test_two_programs_save_tags),
        TEST(test_times_follow_the_files),
        TEST(test_wrong_arguments),
        TEST(test_file_without_room_for_a_disc),
        TEST(test_tag_that_no_header_can_describe),
    };

    return cmocka_run_group_tests(tests, NULL, NULL);
}
