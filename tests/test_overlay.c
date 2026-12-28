/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief The directory tree that shows images as folders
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

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <libsacdvfs/sacd_overlay.h>
#include <libsautil/compat.h>
#include <libsautil/mem.h>
#include <libsautil/sa_path.h>
#include <libsautil/sa_threads.h>

#include "iso_builder.h"
#include "vfs_source.h"

#ifdef _WIN32
#include <direct.h>
#define remove_directory _rmdir
#else
#include <sys/stat.h>
#include <unistd.h>
#define remove_directory rmdir
#endif

#define ROOT "music"
#define TRACK "/Test album/Title/Stereo/01. One.dsf"

static const iso_track_t s_tracks[] = {
    {.frames = 20, .title = "One"},
    {.frames = 5, .title = "Two"},
};

/* =============================================================================
 * Source directory
 * ===========================================================================*/

static void remove_tree(const char *path)
{
    vfs_source_entry_t *entries;
    size_t count;

    if (vfs_source_list(path, &entries, &count) != 0) {
        return;
    }
    for (size_t i = 0; i < count; i++) {
        char child[1024];

        snprintf(child, sizeof(child), "%s/%s", path, entries[i].name);
        if (entries[i].is_dir) {
            remove_tree(child);
        } else {
            sa_unlink(child);
        }
    }
    vfs_source_list_free(entries, count);
    remove_directory(path);
}

static void make_directory(const char *path)
{
    assert_int_equal(sa_mkdir_p(path, NULL, 0755), 0);
}

static void write_text(const char *path, const char *text)
{
    FILE *fp = sa_fopen(path, "wb");

    assert_non_null(fp);
    assert_int_equal(fwrite(text, 1, strlen(text), fp), strlen(text));
    fclose(fp);
}

static void write_disc(const char *path, const char *album)
{
    iso_disc_t disc;
    iso_image_t image;

    iso_default_disc(&disc, FRAME_FORMAT_DSD_3_IN_14);
    disc.album_title = album;
    disc.stereo.tracks = s_tracks;
    disc.stereo.track_count = 2;
    iso_build(&disc, &image);
    assert_true(iso_write(&image, path, 0, 0));
    iso_free(&image);
}

static int setup(void **state)
{
    sacd_overlay_config_t config;

    remove_tree(ROOT);
    make_directory(ROOT);
    sacd_overlay_config_init(&config);
    config.source_dir = ROOT "/";
    config.thread_pool_size = 2;
    *state = sacd_overlay_create(&config);
    return *state ? 0 : -1;
}

static int teardown(void **state)
{
    sacd_overlay_destroy(*state);
    remove_tree(ROOT);
    return 0;
}

/* =============================================================================
 * Helpers
 * ===========================================================================*/

typedef struct {
    sacd_overlay_entry_t entries[16];
    int count;
} listing_t;

static int collect(const sacd_overlay_entry_t *entry, void *userdata)
{
    listing_t *listing = userdata;

    assert_true(listing->count < 16);
    listing->entries[listing->count++] = *entry;
    return 0;
}

/** Compare the names in a directory with a list that is separated by '|'. */
static void assert_names(sacd_overlay_ctx_t *ctx, const char *path, const char *expected)
{
    listing_t listing = {.count = 0};
    char names[4096] = "";
    int count = sacd_overlay_readdir(ctx, path, collect, &listing);

    assert_int_equal(count, listing.count);
    for (int i = 0; i < listing.count; i++) {
        const sacd_overlay_entry_t *listed = &listing.entries[i];
        sacd_overlay_entry_t found;
        char child[1024];

        if (i > 0) {
            strcat(names, "|");
        }
        strcat(names, listed->name);

        /* Programs compare what the listing and the lookup say */
        snprintf(child, sizeof(child), "%s/%s", path, listed->name);
        assert_int_equal(sacd_overlay_stat(ctx, child, &found), SACD_OVERLAY_OK);
        assert_string_equal(found.name, listed->name);
        assert_int_equal(found.type, listed->type);
        assert_int_equal(found.source, listed->source);
        assert_int_equal(found.size, listed->size);
        assert_int_equal(found.mtime, listed->mtime);
        assert_int_equal(found.ctime, listed->ctime);
        assert_int_equal(found.mode, listed->mode);
    }
    assert_string_equal(names, expected);
}

static void assert_missing(sacd_overlay_ctx_t *ctx, const char *path)
{
    sacd_overlay_entry_t entry;
    sacd_overlay_file_t *file;

    assert_int_equal(sacd_overlay_stat(ctx, path, &entry), SACD_OVERLAY_ERROR_NOT_FOUND);
    assert_int_equal(sacd_overlay_open(ctx, path, SACD_OVERLAY_OPEN_READ, &file),
                     SACD_OVERLAY_ERROR_NOT_FOUND);
    assert_null(file);
}

static sacd_overlay_entry_t stat_path(sacd_overlay_ctx_t *ctx, const char *path)
{
    sacd_overlay_entry_t entry;

    assert_int_equal(sacd_overlay_stat(ctx, path, &entry), SACD_OVERLAY_OK);
    return entry;
}

static sacd_overlay_file_t *open_path(sacd_overlay_ctx_t *ctx, const char *path, int flags)
{
    sacd_overlay_file_t *file;

    assert_int_equal(sacd_overlay_open(ctx, path, flags, &file), SACD_OVERLAY_OK);
    assert_non_null(file);
    return file;
}

/** Read up to 63 bytes as text. */
static const char *read_text(sacd_overlay_file_t *file, uint64_t offset)
{
    static char text[64];
    size_t count;

    assert_int_equal(sacd_overlay_read(file, text, sizeof(text) - 1, offset, &count),
                     SACD_OVERLAY_OK);
    text[count] = '\0';
    return text;
}

static void write_at(sacd_overlay_file_t *file, const char *text, uint64_t offset)
{
    size_t count;

    assert_int_equal(sacd_overlay_write(file, text, strlen(text), offset, &count),
                     SACD_OVERLAY_OK);
    assert_int_equal(count, strlen(text));
}

/* =============================================================================
 * Tree
 * ===========================================================================*/

static void test_tree(void **state)
{
    sacd_overlay_ctx_t *ctx = *state;

    make_directory(ROOT "/Jazz/Deeper");
    write_disc(ROOT "/Jazz/Deeper/Album.iso", "Title");
    write_text(ROOT "/Jazz/cover.jpg", "picture");
    write_text(ROOT "/empty.iso", "");
    write_text(ROOT "/other.iso", "not an SACD");
    write_text(ROOT "/other.iso.xml", "x");
    write_text(ROOT "/notes.xml", "notes");

    assert_names(ctx, "", "Jazz|notes.xml");
    assert_names(ctx, "/Jazz", "Deeper|cover.jpg");
    assert_names(ctx, "/Jazz/Deeper", "Album");
    assert_names(ctx, "/Jazz/Deeper/Album", "Title");
    assert_names(ctx, "/Jazz/Deeper/Album/Title", "Stereo");
    assert_names(ctx, "/Jazz/Deeper/Album/Title/Stereo", "01. One.dsf|02. Two.dsf");

    assert_int_equal(stat_path(ctx, "/").type, SACD_OVERLAY_ENTRY_DIRECTORY);
    assert_int_equal(stat_path(ctx, "/Jazz").type, SACD_OVERLAY_ENTRY_DIRECTORY);
    assert_int_equal(stat_path(ctx, "/Jazz/Deeper/Album").type, SACD_OVERLAY_ENTRY_ISO_FOLDER);
    assert_int_equal(stat_path(ctx, "/Jazz/cover.jpg").size, 7);

    assert_missing(ctx, "/other");
    assert_missing(ctx, "/other.iso");
    assert_missing(ctx, "/other.iso.xml");
    assert_missing(ctx, "/Jazz/Deeper/Album.iso");
    assert_missing(ctx, "/Jazz/cover.jpg/x");
}

static void test_lookup_without_listing(void **state)
{
    sacd_overlay_ctx_t *ctx = *state;
    listing_t listing = {.count = 0};
    sacd_overlay_file_t *file;

    make_directory(ROOT "/A/B");
    write_disc(ROOT "/A/B/Album.ISO", "Title");
    file = open_path(ctx, "//A/B//Album/Title/Stereo/02. Two.dsf", SACD_OVERLAY_OPEN_READ);
    assert_memory_equal(read_text(file, 0), "DSD ", 4);
    sacd_overlay_close(file);

    assert_int_equal(sacd_overlay_open(ctx, "/A/B/Album/Title/Stereo", SACD_OVERLAY_OPEN_READ, &file),
                     SACD_OVERLAY_ERROR_IS_DIR);
    assert_int_equal(sacd_overlay_open(ctx, "/A/B", SACD_OVERLAY_OPEN_READ, &file),
                     SACD_OVERLAY_ERROR_IS_DIR);
    assert_int_equal(
        sacd_overlay_readdir(ctx, "/A/B/Album/Title/Stereo/02. Two.dsf", collect, &listing),
        SACD_OVERLAY_ERROR_NOT_DIR);
    assert_int_equal(sacd_overlay_readdir(ctx, "/A/C", collect, &listing),
                     SACD_OVERLAY_ERROR_NOT_FOUND);
}

static void test_source_paths(void **state)
{
    sacd_overlay_ctx_t *ctx = *state;
    char path[SACD_OVERLAY_MAX_PATH];

    assert_string_equal(sacd_overlay_get_source_dir(ctx), ROOT);
    make_directory(ROOT "/A");
    write_text(ROOT "/A/notes.txt", "x");
    write_disc(ROOT "/A/Album.iso", "Title");
    write_text(ROOT "/A/other.iso", "x");
    assert_int_equal(sacd_overlay_get_mounted_iso_count(ctx), 0);

    assert_int_equal(sacd_overlay_get_source_path(ctx, "/A//notes.txt", path, sizeof(path)),
                     SACD_OVERLAY_OK);
    assert_string_equal(path, ROOT "/A/notes.txt");
    assert_int_equal(sacd_overlay_get_source_path(ctx, "/A/new.txt", path, sizeof(path)),
                     SACD_OVERLAY_OK);
    assert_string_equal(path, ROOT "/A/new.txt");
    assert_int_equal(sacd_overlay_get_source_path(ctx, "/A/new.txt", path, 5),
                     SACD_OVERLAY_ERROR_INVALID_PARAMETER);
    assert_int_equal(sacd_overlay_get_source_path(ctx, "/A/Album/Title", path, sizeof(path)),
                     SACD_OVERLAY_ERROR_INVALID_PARAMETER);
    assert_int_equal(sacd_overlay_get_source_path(ctx, "/../x", path, sizeof(path)),
                     SACD_OVERLAY_ERROR_NOT_FOUND);

    assert_true(sacd_overlay_is_virtual_path(ctx, "/A/Album"));
    assert_true(sacd_overlay_is_virtual_path(ctx, "/A/Album/Title/Stereo/01. One.dsf"));
    assert_false(sacd_overlay_is_virtual_path(ctx, "/A"));
    assert_false(sacd_overlay_is_virtual_path(ctx, "/A/notes.txt"));
    assert_false(sacd_overlay_is_virtual_path(ctx, "/A/other"));
    assert_names(ctx, "/A", "Album|notes.txt");
    assert_int_equal(sacd_overlay_get_mounted_iso_count(ctx), 1);
    assert_int_equal(sa_unlink(ROOT "/A/Album.iso"), 0);
    assert_int_equal(sacd_overlay_get_mounted_iso_count(ctx), 0);
}

static void test_same_names(void **state)
{
    sacd_overlay_ctx_t *ctx = *state;

    make_directory(ROOT "/Album");
    write_text(ROOT "/Album/real.txt", "real");
    write_disc(ROOT "/Album.iso", "First");
    /* Found before anything was listed */
    assert_int_equal(stat_path(ctx, "/Album (1)/First/Stereo/01. One.dsf").type,
                     SACD_OVERLAY_ENTRY_FILE);
    assert_names(ctx, "", "Album|Album (1)");
    assert_names(ctx, "/Album", "real.txt");

    /* A real entry that has the next name, too */
    write_text(ROOT "/Album (1)", "text");
    assert_names(ctx, "", "Album|Album (1)|Album (2)");
    assert_int_equal(stat_path(ctx, "/Album (1)").size, 4);
    assert_names(ctx, "/Album (2)", "First");
}

#ifndef _WIN32 /* Names differ in more than case there */
static void test_images_that_differ_in_case(void **state)
{
    sacd_overlay_ctx_t *ctx = *state;
    struct stat info;

    write_disc(ROOT "/Album.ISO", "Upper");
    if (sa_stat(ROOT "/Album.iso", &info) == 0) {
        skip();
    }
    write_disc(ROOT "/Album.iso", "Lower");
    assert_names(ctx, "", "Album|Album (1)");
    assert_names(ctx, "/Album", "Upper");
    assert_names(ctx, "/Album (1)", "Lower");
}
#endif

static void test_no_way_out(void **state)
{
    sacd_overlay_ctx_t *ctx = *state;

    write_text("outside.txt", "secret");
    make_directory(ROOT "/dir");
    write_text(ROOT "/..dots..", "fine");
    assert_missing(ctx, "/../outside.txt");
    assert_missing(ctx, "/dir/../../outside.txt");
    assert_missing(ctx, "/dir/..");
    assert_int_equal(stat_path(ctx, "/..dots..").size, 4);
    remove("outside.txt");
}

#ifndef _WIN32 /* A whole path is limited to 260 characters there */
static void test_long_names(void **state)
{
    sacd_overlay_ctx_t *ctx = *state;
    char name[252], source[300], path[600], expected[600];
    static char huge[20001];

    memset(name, 'n', sizeof(name) - 1);
    name[sizeof(name) - 1] = '\0';
    snprintf(source, sizeof(source), "%s/%s.iso", ROOT, name);
    write_disc(source, "Title");
    assert_names(ctx, "", name);
    snprintf(path, sizeof(path), "/%s", name);
    assert_names(ctx, path, "Title");

    /* No room for the number at the end */
    snprintf(source, sizeof(source), "%s/%s", ROOT, name);
    write_text(source, "x");
    snprintf(expected, sizeof(expected), "%s|%.239s (1)", name, name);
    assert_names(ctx, "", expected);

    memset(huge, 'x', sizeof(huge) - 1);
    huge[0] = '/';
    assert_missing(ctx, huge);
}
#endif

/* =============================================================================
 * Changes
 * ===========================================================================*/

static void test_images_come_and_go(void **state)
{
    sacd_overlay_ctx_t *ctx = *state;
    uint64_t size;

    assert_missing(ctx, "/Album/Title/Stereo");
    write_text(ROOT "/Album.iso", "still being copied");
    assert_missing(ctx, "/Album/Title/Stereo");
    assert_names(ctx, "", "");

    write_disc(ROOT "/Album.iso", "Title");
    size = stat_path(ctx, "/Album/Title/Stereo/01. One.dsf").size;
    assert_true(size > 0);

    assert_int_equal(sa_rename(ROOT "/Album.iso", ROOT "/Renamed.iso"), 0);
    assert_missing(ctx, "/Album/Title/Stereo/01. One.dsf");
    assert_names(ctx, "", "Renamed");
    assert_int_equal(stat_path(ctx, "/Renamed/Title/Stereo/01. One.dsf").size, size);

    assert_int_equal(sa_unlink(ROOT "/Renamed.iso"), 0);
    assert_names(ctx, "", "");
    assert_missing(ctx, "/Renamed");
}

static void test_times_are_those_of_the_image(void **state)
{
    sacd_overlay_ctx_t *ctx = *state;
    static const char *const paths[] = {"/Test album", "/Test album/Title/Stereo", TRACK};
    struct stat info;

    write_disc(ROOT "/Test album.iso", "Title");
    assert_int_equal(sa_stat(ROOT "/Test album.iso", &info), 0);
    for (size_t i = 0; i < sizeof(paths) / sizeof(paths[0]); i++) {
        const sacd_overlay_entry_t entry = stat_path(ctx, paths[i]);

        assert_int_equal(entry.mtime, info.st_mtime);
#ifndef _WIN32 /* The creation time there */
        assert_int_equal(entry.ctime, info.st_ctime);
#endif
    }
}

static void test_tag_edit(void **state)
{
    sacd_overlay_ctx_t *ctx = *state;
    sacd_overlay_config_t config;
    sacd_overlay_ctx_t *other;
    sacd_overlay_file_t *file, *reader;
    sacd_overlay_entry_t entry;
    uint64_t tag_offset, size;
    size_t count;

    write_disc(ROOT "/Test album.iso", "Title");
    reader = open_path(ctx, TRACK, SACD_OVERLAY_OPEN_READ);
    assert_int_equal(sacd_overlay_write(reader, "x", 1, 0, &count), SACD_OVERLAY_ERROR_ACCESS);
    assert_int_equal(sacd_overlay_truncate(reader, 0), SACD_OVERLAY_ERROR_ACCESS);

    file = open_path(ctx, TRACK, SACD_OVERLAY_OPEN_READ | SACD_OVERLAY_OPEN_WRITE);
    assert_int_equal(sacd_overlay_truncate(file, 0), SACD_OVERLAY_OK);
    assert_int_equal(sacd_overlay_fstat(file, &entry), SACD_OVERLAY_OK);
    tag_offset = entry.size;
    write_at(file, "ID3 new tag", tag_offset);
    assert_int_equal(sacd_overlay_fstat(file, &entry), SACD_OVERLAY_OK);
    assert_int_equal(entry.size, tag_offset + 11);
    assert_int_equal(sacd_overlay_file_size(file, &size), SACD_OVERLAY_OK);
    assert_int_equal(size, entry.size);
    assert_int_equal(sacd_overlay_flush(file), SACD_OVERLAY_OK);

    /* In this overlay, in a file opened before, and in one that starts now */
    assert_int_equal(stat_path(ctx, TRACK).size, tag_offset + 11);
    assert_int_equal(sacd_overlay_close(file), SACD_OVERLAY_OK);
    sacd_overlay_close(reader);
    reader = open_path(ctx, TRACK, SACD_OVERLAY_OPEN_READ);
    assert_string_equal(read_text(reader, tag_offset), "ID3 new tag");
    sacd_overlay_close(reader);
    assert_names(ctx, "", "Test album");

    sacd_overlay_config_init(&config);
    config.source_dir = ROOT;
    other = sacd_overlay_create(&config);
    reader = open_path(other, TRACK, SACD_OVERLAY_OPEN_READ);
    assert_string_equal(read_text(reader, tag_offset), "ID3 new tag");
    sacd_overlay_close(reader);
    sacd_overlay_destroy(other);

    /* As a tag editor on another computer does it */
    assert_int_equal(sa_unlink(ROOT "/Test album.iso.xml"), 0);
    assert_int_not_equal(stat_path(ctx, TRACK).size, tag_offset + 11);
}

/* =============================================================================
 * Files of the source directory
 * ===========================================================================*/

static void test_real_files(void **state)
{
    sacd_overlay_ctx_t *ctx = *state;
    sacd_overlay_file_t *file, *reader;
    size_t count;

    write_text(ROOT "/list.txt", "0123456789");
    file = open_path(ctx, "/list.txt", SACD_OVERLAY_OPEN_READ | SACD_OVERLAY_OPEN_WRITE);
    reader = open_path(ctx, "/list.txt", SACD_OVERLAY_OPEN_READ);
    assert_string_equal(read_text(reader, 4), "456789");
    assert_string_equal(read_text(reader, 10), "");
    assert_string_equal(read_text(reader, 1000), "");
    write_at(file, "abc", 8);
    assert_string_equal(read_text(reader, 6), "67abc");
    assert_int_equal(sacd_overlay_truncate(file, 9), SACD_OVERLAY_OK);
    assert_string_equal(read_text(reader, 6), "67a");
    assert_int_equal(stat_path(ctx, "/list.txt").size, 9);
    assert_int_equal(sacd_overlay_write(reader, "x", 1, 0, &count), SACD_OVERLAY_ERROR_ACCESS);
    assert_int_equal(sacd_overlay_close(reader), SACD_OVERLAY_OK);
    assert_int_equal(sacd_overlay_close(file), SACD_OVERLAY_OK);
}

/* =============================================================================
 * Several threads
 * ===========================================================================*/

typedef struct {
    sacd_overlay_ctx_t *ctx;
    sacd_overlay_file_t *shared;
    int number;
    int failures;
} worker_t;

static int count_entry(const sacd_overlay_entry_t *entry, void *userdata)
{
    (void)entry;
    (*(int *)userdata)++;
    return 0;
}

static int run_worker(void *arg)
{
    worker_t *worker = arg;
    char path[100];

    for (int round = 0; round < 40; round++) {
        const int album = (worker->number + round) % 4;
        const uint64_t offset = (uint64_t)(worker->number * 37 + round) % 990;
        sacd_overlay_file_t *file = NULL;
        char text[8];
        size_t count = 0;
        int entries = 0;

        sacd_overlay_read(worker->shared, text, 5, offset * 5, &count);
        worker->failures += count != 5 || (uint64_t)atoi(text) != offset;

        if (round % 8 == worker->number) {
            worker->failures += sacd_overlay_readdir(worker->ctx, "/", count_entry, &entries) != 5;
        }
        snprintf(path, sizeof(path), "/Album %d/Title/Stereo/01. One.dsf", album);
        if (sacd_overlay_open(worker->ctx, path, SACD_OVERLAY_OPEN_READ, &file) !=
            SACD_OVERLAY_OK) {
            worker->failures++;
            continue;
        }
        sacd_overlay_read(file, text, 4, 0, &count);
        worker->failures += count != 4 || memcmp(text, "DSD ", 4) != 0;
        sacd_overlay_read(file, text, 4, 100000, &count);
        worker->failures += count != 4;
        sacd_overlay_close(file);
    }
    return 0;
}

static void test_threads(void **state)
{
    sacd_overlay_ctx_t *ctx = *state;
    static char numbers[5001];
    thrd_t threads[8];
    worker_t workers[8];

    for (int i = 0; i < 4; i++) {
        char path[100];

        snprintf(path, sizeof(path), "%s/Album %d.iso", ROOT, i);
        write_disc(path, "Title");
    }
    for (int i = 0; i < 1000; i++) {
        snprintf(numbers + i * 5, 6, "%04d ", i);
    }
    write_text(ROOT "/numbers", numbers);
    for (int i = 0; i < 8; i++) {
        workers[i] = (worker_t){.ctx = ctx, .number = i};
        workers[i].shared = i == 0 ? open_path(ctx, "/numbers", SACD_OVERLAY_OPEN_READ)
                                   : workers[0].shared;
    }
    for (int i = 0; i < 8; i++) {
        assert_int_equal(thrd_create(&threads[i], run_worker, &workers[i]), thrd_success);
    }
    for (int i = 0; i < 8; i++) {
        thrd_join(threads[i], NULL);
    }
    for (int i = 0; i < 8; i++) {
        assert_int_equal(workers[i].failures, 0);
    }
    sacd_overlay_close(workers[0].shared);
}

/* =============================================================================
 * Errors
 * ===========================================================================*/

#ifndef _WIN32
static void test_unreadable_image_stays_listed(void **state)
{
    sacd_overlay_ctx_t *ctx = *state;
    listing_t listing = {.count = 0};
    sacd_overlay_entry_t entry;
    sacd_overlay_file_t *file;

    if (geteuid() == 0) {
        skip(); /* May read every file */
    }
    write_disc(ROOT "/Album.iso", "Title");
    assert_int_equal(chmod(ROOT "/Album.iso", 0), 0);
    write_text(ROOT "/other.iso", "not an SACD");
    assert_int_equal(sacd_overlay_readdir(ctx, "/", collect, &listing), 1);
    assert_string_equal(listing.entries[0].name, "Album");
    assert_int_equal(listing.entries[0].type, SACD_OVERLAY_ENTRY_ISO_FOLDER);
    assert_int_equal(sacd_overlay_stat(ctx, "/Album", &entry), SACD_OVERLAY_ERROR_IO);
    assert_int_equal(sacd_overlay_open(ctx, "/Album/Title/Stereo/01. One.dsf",
                                       SACD_OVERLAY_OPEN_READ, &file), SACD_OVERLAY_ERROR_IO);
    assert_int_equal(sacd_overlay_readdir(ctx, "/Album", collect, &listing),
                     SACD_OVERLAY_ERROR_IO);

    assert_int_equal(chmod(ROOT "/Album.iso", 0644), 0);
    assert_names(ctx, "/", "Album");
    assert_names(ctx, "/Album", "Title");
}
#endif

static void test_lack_of_memory_is_no_missing_file(void **state)
{
    sacd_overlay_ctx_t *ctx = *state;
    listing_t listing = {.count = 0};
    sacd_overlay_entry_t entry;
    int listed, found;

    write_disc(ROOT "/Album.iso", "Title");
    sa_max_alloc(8192);
    listed = sacd_overlay_readdir(ctx, "/", collect, &listing);
    found = sacd_overlay_stat(ctx, "/Album", &entry);
    sa_max_alloc(INT_MAX);
    assert_int_equal(listed, SACD_OVERLAY_ERROR_MEMORY);
    assert_int_equal(found, SACD_OVERLAY_ERROR_MEMORY);
    assert_names(ctx, "/", "Album");
}

#ifndef _WIN32
static void test_open_file_outlives_its_name(void **state)
{
    sacd_overlay_ctx_t *ctx = *state;
    sacd_overlay_file_t *file;
    sacd_overlay_entry_t entry;

    write_text(ROOT "/list.txt", "0123456789");
    file = open_path(ctx, "/list.txt", SACD_OVERLAY_OPEN_READ);
    assert_int_equal(sa_unlink(ROOT "/list.txt"), 0);
    assert_missing(ctx, "/list.txt");
    assert_int_equal(sacd_overlay_fstat(file, &entry), SACD_OVERLAY_OK);
    assert_string_equal(entry.name, "list.txt");
    assert_int_equal(entry.size, 10);
    sacd_overlay_close(file);
}
#endif

static void test_arguments_are_checked(void **state)
{
    sacd_overlay_ctx_t *ctx = *state;
    sacd_overlay_config_t config;
    sacd_overlay_entry_t entry;
    sacd_overlay_file_t *file;

    sacd_overlay_config_init(&config);
    assert_null(sacd_overlay_create(&config));
    config.source_dir = "missing directory";
    assert_null(sacd_overlay_create(&config));
    assert_null(sacd_overlay_create(NULL));
    sacd_overlay_destroy(NULL);
    assert_int_equal(sacd_overlay_stat(ctx, NULL, &entry), SACD_OVERLAY_ERROR_INVALID_PARAMETER);
    assert_int_equal(sacd_overlay_open(NULL, "/", SACD_OVERLAY_OPEN_READ, &file),
                     SACD_OVERLAY_ERROR_INVALID_PARAMETER);
    assert_int_equal(sacd_overlay_close(NULL), SACD_OVERLAY_ERROR_INVALID_PARAMETER);
}

#define TEST(name) cmocka_unit_test_setup_teardown(name, setup, teardown)

int main(void)
{
    const struct CMUnitTest tests[] = {
        TEST(test_tree),
        TEST(test_lookup_without_listing),
        TEST(test_source_paths),
        TEST(test_same_names),
#ifndef _WIN32
        TEST(test_images_that_differ_in_case),
        TEST(test_long_names),
#endif
        TEST(test_no_way_out),
        TEST(test_images_come_and_go),
        TEST(test_times_are_those_of_the_image),
        TEST(test_tag_edit),
        TEST(test_real_files),
        TEST(test_threads),
        TEST(test_lack_of_memory_is_no_missing_file),
#ifndef _WIN32
        TEST(test_unreadable_image_stays_listed),
        TEST(test_open_file_outlives_its_name),
#endif
        TEST(test_arguments_are_checked),
    };

    return cmocka_run_group_tests(tests, NULL, NULL);
}
