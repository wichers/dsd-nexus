/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Failures, cancellation, reuse and damaged tags in libdsdpipe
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


#include "dsdpipe_fixtures.h"
#include "dsdpipe_internal.h"
#include "id3_parser.h"

#include <libsautil/mem.h>

#include <libdsdpipe/dsdpipe.h>
#include <libsautil/log.h>
#include <libsautil/mem.h>
#include <libsautil/sa_path.h>
#include <libsautil/sa_threads.h>

#include <limits.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <setjmp.h>
#include <cmocka.h>

#ifndef _WIN32
#include <unistd.h>
#endif

/* More frames than the pipeline holds at a time without DST */
#define LONG_TRACK_FRAMES 300

/** Pipeline that reads a DSF file of the given length */
static dsdpipe_t *create_pipe(uint32_t frames)
{
    size_t size = frames * dsd_frame_bytes(DSD64_RATE, 2);
    uint8_t *dsd = make_noise(size, frames);
    write_dsf("in.dsf", DSD64_RATE, 2, dsd, size, NULL, 0);
    free(dsd);

    dsdpipe_t *pipe = dsdpipe_create();
    assert_non_null(pipe);
    dsdpipe_set_track_filename_format(pipe, DSDPIPE_TRACK_NUM_ONLY);
    assert_int_equal(dsdpipe_set_source_dsf(pipe, "in.dsf"), DSDPIPE_OK);
    return pipe;
}

static void assert_complete_dsf(const char *path, uint32_t frames)
{
    size_t size;
    free(read_dsf(path, &size));
    assert_int_equal(size, frames * dsd_frame_bytes(DSD64_RATE, 2));
}

typedef int (*add_sink_fn)(dsdpipe_t *pipe, const char *path);

static int add_wav(dsdpipe_t *pipe, const char *path)
{
    return dsdpipe_add_sink_wav(pipe, path, 24, 0);
}

static int add_flac(dsdpipe_t *pipe, const char *path)
{
    return dsdpipe_add_sink_flac(pipe, path, 24, 0);
}

static int add_wavpack(dsdpipe_t *pipe, const char *path)
{
    return dsdpipe_add_sink_wavpack(pipe, path, DSDPIPE_WAVPACK_DSD);
}

static int add_wavpack_float(dsdpipe_t *pipe, const char *path)
{
    return dsdpipe_add_sink_wavpack(pipe, path, DSDPIPE_WAVPACK_FLOAT);
}

static int add_dsf(dsdpipe_t *pipe, const char *path)
{
    return dsdpipe_add_sink_dsf(pipe, path, true);
}

static int add_dsdiff(dsdpipe_t *pipe, const char *path)
{
    return dsdpipe_add_sink_dsdiff(pipe, path, false, false, true);
}

static int add_edit_master(dsdpipe_t *pipe, const char *path)
{
    return dsdpipe_add_sink_dsdiff(pipe, path, false, true, true);
}

static int add_cue(dsdpipe_t *pipe, const char *path)
{
    return dsdpipe_add_sink_cue(pipe, path, "audio.wav");
}

static const struct {
    const char *track_file;     /**< Name of the first track, NULL for one file per run */
    add_sink_fn add;
} s_sinks[] = {
    {"01.wav", add_wav},
    {"01.flac", add_flac},
    {"01.wv", add_wavpack},
    {"01.wv", add_wavpack_float},
    {"01.dsf", add_dsf},
    {"01.dff", add_dsdiff},
    {NULL, dsdpipe_add_sink_print},
    {NULL, dsdpipe_add_sink_xml},
    {NULL, add_cue},
};

#define SINK_COUNT (sizeof(s_sinks) / sizeof(s_sinks[0]))

static bool sink_available(size_t i)
{
    if (s_sinks[i].add == add_wavpack || s_sinks[i].add == add_wavpack_float) {
        return dsdpipe_has_wavpack_support();
    }
    return s_sinks[i].add != add_flac || dsdpipe_has_flac_support();
}

/* =============================================================================
 * Failing outputs
 * ===========================================================================*/

/** No sink can write below a path that is a file, and the other output is closed properly */
static void test_output_that_cannot_be_created(void **state)
{
    (void)state;
    write_file("file", (const uint8_t *)"x", 1);

    for (size_t i = 0; i < SINK_COUNT; i++) {
        if (!sink_available(i)) {
            continue;
        }
        dsdpipe_t *pipe = create_pipe(2);
        assert_int_equal(add_dsf(pipe, "out"), DSDPIPE_OK);
        assert_int_equal(s_sinks[i].add(pipe, "file/sub"), DSDPIPE_OK);
        if (dsdpipe_run(pipe) == DSDPIPE_OK) {
            fail_msg("Sink %zu reported success", i);
        }
        assert_string_not_equal(dsdpipe_get_error_message(pipe), "");
        dsdpipe_destroy(pipe);
    }
}

/** Metadata files are created last; the audio written before them stays usable */
static void test_failing_finalize_is_an_error(void **state)
{
    (void)state;
    static const add_sink_fn sinks[] = {dsdpipe_add_sink_xml, add_cue};

    /* A directory cannot be written as a file */
    assert_int_equal(sa_mkdir_p("directory", NULL, 0755), 0);
    for (size_t i = 0; i < sizeof(sinks) / sizeof(sinks[0]); i++) {
        dsdpipe_t *pipe = create_pipe(2);
        assert_int_equal(sinks[i](pipe, "directory"), DSDPIPE_OK);
        assert_int_equal(add_dsf(pipe, "out"), DSDPIPE_OK);
        assert_int_not_equal(dsdpipe_run(pipe), DSDPIPE_OK);
        dsdpipe_destroy(pipe);
        assert_complete_dsf("out/01.dsf", 2);
    }
}

#ifndef _WIN32
/** A full disk is an error, however little data is left when it shows */
static void test_full_disk_is_an_error(void **state)
{
    (void)state;
    if (access("/dev/full", W_OK) != 0) {
        skip();
    }

    for (size_t i = 0; i < SINK_COUNT; i++) {
        if (!sink_available(i)) {
            continue;
        }
        for (uint32_t frames = 1; frames <= 40; frames += 39) {
            char path[64] = "full";
            if (s_sinks[i].track_file) {
                snprintf(path, sizeof(path), "out%zu_%u", i, frames);
            }
            dsdpipe_t *pipe = create_pipe(frames);
            if (s_sinks[i].track_file) {
                char link[128];
                assert_int_equal(s_sinks[i].add(pipe, path), DSDPIPE_OK);
                assert_int_equal(dsdpipe_run(pipe), DSDPIPE_OK);
                snprintf(link, sizeof(link), "%s/%s", path, s_sinks[i].track_file);
                assert_int_equal(remove(link), 0);
                assert_int_equal(symlink("/dev/full", link), 0);
            } else {
                assert_int_equal(s_sinks[i].add(pipe, "/dev/full"), DSDPIPE_OK);
            }
            if (dsdpipe_run(pipe) == DSDPIPE_OK) {
                fail_msg("Sink %zu reported success for %u frames", i, frames);
            }
            dsdpipe_destroy(pipe);
        }
    }
}

/** Without padding, a track is completed when the next one starts or the run ends */
static void test_full_disk_without_padding(void **state)
{
    (void)state;
    if (access("/dev/full", W_OK) != 0) {
        skip();
    }

    const marker_t markers[] = {
        {MARK_TRACK_START, 0}, {MARK_TRACK_START, DSD64_RATE / FRAME_RATE}
    };
    uint8_t *dsd = make_noise(2 * dsd_frame_bytes(DSD64_RATE, 2), 1);
    write_dff_audio("in.dff", DSD64_RATE, 2, false, dsd, 2, markers, 2);
    free(dsd);

    static const char *const files[] = {"out/01.dsf", "out/02.dsf"};
    for (int i = 0; i < 2; i++) {
        dsdpipe_t *pipe = dsdpipe_create();
        assert_non_null(pipe);
        dsdpipe_set_track_filename_format(pipe, DSDPIPE_TRACK_NUM_ONLY);
        assert_int_equal(dsdpipe_set_source_dsdiff(pipe, "in.dff"), DSDPIPE_OK);
        assert_int_equal(dsdpipe_set_dsf_no_padding(pipe, true), DSDPIPE_OK);
        assert_int_equal(add_dsf(pipe, "out"), DSDPIPE_OK);
        assert_int_equal(dsdpipe_run(pipe), DSDPIPE_OK);

        assert_int_equal(remove(files[i]), 0);
        assert_int_equal(symlink("/dev/full", files[i]), 0);
        assert_int_not_equal(dsdpipe_run(pipe), DSDPIPE_OK);
        dsdpipe_destroy(pipe);
        assert_int_equal(remove(files[i]), 0);
    }
}
#endif

static void test_truncated_source_is_an_error(void **state)
{
    (void)state;
    dsdpipe_destroy(create_pipe(100));
    size_t size;
    uint8_t *file = read_file("in.dsf", &size);

    dsdpipe_t *pipe = dsdpipe_create();
    assert_non_null(pipe);
    dsdpipe_set_track_filename_format(pipe, DSDPIPE_TRACK_NUM_ONLY);
    assert_int_equal(dsdpipe_set_source_dsf(pipe, "in.dsf"), DSDPIPE_OK);
    write_file("in.dsf", file, size / 2);
    free(file);

    assert_int_equal(add_dsf(pipe, "out"), DSDPIPE_OK);
    assert_int_equal(dsdpipe_run(pipe), DSDPIPE_ERROR_READ);
    dsdpipe_destroy(pipe);
}

static void test_impossible_pcm_rates_are_rejected(void **state)
{
    (void)state;
    dsdpipe_t *pipe = create_pipe(1);
    assert_int_equal(dsdpipe_add_sink_wav(pipe, "a", 24, 88200), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_wav(pipe, "b", 24, 176400), DSDPIPE_OK);
    assert_int_not_equal(dsdpipe_run(pipe), DSDPIPE_OK);
    dsdpipe_destroy(pipe);

    pipe = create_pipe(1);
    assert_int_equal(dsdpipe_add_sink_wav(pipe, "a", 24, 50000), DSDPIPE_OK);
    assert_int_equal(dsdpipe_run(pipe), DSDPIPE_ERROR_UNSUPPORTED);
    dsdpipe_destroy(pipe);
}

/* =============================================================================
 * Cancellation
 * ===========================================================================*/

typedef struct canceller_s {
    dsdpipe_t *pipe;
    atomic_bool running;
    uint64_t frames_done;
    int calls;
} canceller_t;

static int count_progress(const dsdpipe_progress_t *progress, void *userdata)
{
    canceller_t *canceller = userdata;
    canceller->calls++;
    canceller->frames_done = progress->frames_done;
    return 0;
}

static int cancel_from_callback(const dsdpipe_progress_t *progress, void *userdata)
{
    count_progress(progress, userdata);
    dsdpipe_cancel(((canceller_t *)userdata)->pipe);
    return 0;
}

static int stop_by_result(const dsdpipe_progress_t *progress, void *userdata)
{
    count_progress(progress, userdata);
    return 1;
}

static int wait_for_cancel(const dsdpipe_progress_t *progress, void *userdata)
{
    canceller_t *canceller = userdata;
    count_progress(progress, userdata);
    atomic_store(&canceller->running, true);
    while (!dsdpipe_is_cancelled(canceller->pipe)) {
        thrd_yield();
    }
    return 0;
}

static int cancel_thread(void *arg)
{
    canceller_t *canceller = arg;
    while (!atomic_load(&canceller->running)) {
        thrd_yield();
    }
    dsdpipe_cancel(canceller->pipe);
    return 0;
}

static void test_cancel_before_a_run(void **state)
{
    (void)state;
    canceller_t canceller = {.pipe = create_pipe(2)};
    dsdpipe_t *pipe = canceller.pipe;
    dsdpipe_set_progress_callback(pipe, count_progress, &canceller);
    assert_int_equal(add_dsf(pipe, "out"), DSDPIPE_OK);

    dsdpipe_cancel(pipe);
    assert_int_equal(dsdpipe_run(pipe), DSDPIPE_ERROR_CANCELLED);
    assert_int_equal(dsdpipe_run(pipe), DSDPIPE_ERROR_CANCELLED);
    assert_int_equal(canceller.calls, 0);
    assert_false(file_exists("out/01.dsf"));

    assert_int_equal(dsdpipe_reset(pipe), DSDPIPE_OK);
    assert_false(dsdpipe_is_cancelled(pipe));
    assert_int_equal(add_dsf(pipe, "out"), DSDPIPE_OK);
    assert_int_equal(dsdpipe_run(pipe), DSDPIPE_OK);
    dsdpipe_destroy(pipe);
    assert_complete_dsf("out/01.dsf", 2);
}

/** The run ends after the step in which it is cancelled, also while DST is decoded */
static void check_cancel_during_run(bool dst, dsdpipe_progress_cb callback, bool from_thread)
{
    canceller_t canceller = {.pipe = create_pipe(LONG_TRACK_FRAMES)};
    dsdpipe_t *pipe = canceller.pipe;
    thrd_t thread;

    if (dst) {
        uint8_t *dsd = make_noise(LONG_TRACK_FRAMES * dsd_frame_bytes(DSD64_RATE, 2), 1);
        write_dff_audio("in.dff", DSD64_RATE, 2, true, dsd, LONG_TRACK_FRAMES, NULL, 0);
        free(dsd);
        assert_int_equal(dsdpipe_set_source_dsdiff(pipe, "in.dff"), DSDPIPE_OK);
    }
    dsdpipe_set_progress_callback(pipe, callback, &canceller);
    assert_int_equal(add_dsf(pipe, "out"), DSDPIPE_OK);

    if (from_thread) {
        assert_int_equal(thrd_create(&thread, cancel_thread, &canceller), thrd_success);
    }
    assert_int_equal(dsdpipe_run(pipe), DSDPIPE_ERROR_CANCELLED);
    if (from_thread) {
        thrd_join(thread, NULL);
    }
    assert_int_equal(canceller.calls, 1);
    assert_true(canceller.frames_done < LONG_TRACK_FRAMES);

    /* What was written until then is a readable file */
    size_t size;
    free(read_dsf("out/01.dsf", &size));
    assert_int_equal(size, canceller.frames_done * dsd_frame_bytes(DSD64_RATE, 2));
    dsdpipe_destroy(pipe);
}

static void test_cancel_from_callback(void **state)
{
    (void)state;
    check_cancel_during_run(false, cancel_from_callback, false);
    check_cancel_during_run(true, cancel_from_callback, false);
}

static void test_callback_result_cancels(void **state)
{
    (void)state;
    check_cancel_during_run(false, stop_by_result, false);
}

static void test_cancel_from_another_thread(void **state)
{
    (void)state;
    check_cancel_during_run(false, wait_for_cancel, true);
    check_cancel_during_run(true, wait_for_cancel, true);
}

/** A cancel at any moment ends the run without a deadlock */
static void test_cancel_at_any_moment(void **state)
{
    (void)state;
    for (int i = 0; i < 20; i++) {
        canceller_t canceller = {.pipe = create_pipe(20)};
        thrd_t thread;
        atomic_store(&canceller.running, true);
        assert_int_equal(add_wav(canceller.pipe, "out"), DSDPIPE_OK);
        assert_int_equal(thrd_create(&thread, cancel_thread, &canceller), thrd_success);
        int result = dsdpipe_run(canceller.pipe);
        thrd_join(thread, NULL);
        assert_true(result == DSDPIPE_OK || result == DSDPIPE_ERROR_CANCELLED);
        dsdpipe_destroy(canceller.pipe);
    }
}

/* =============================================================================
 * Reuse
 * ===========================================================================*/

static void test_run_again(void **state)
{
    (void)state;
    dsdpipe_t *pipe = create_pipe(3);
    assert_int_equal(add_dsf(pipe, "out"), DSDPIPE_OK);
    assert_int_equal(add_wav(pipe, "out"), DSDPIPE_OK);
    assert_int_equal(dsdpipe_run(pipe), DSDPIPE_OK);
    assert_int_equal(remove("out/01.dsf"), 0);
    assert_int_equal(dsdpipe_run(pipe), DSDPIPE_OK);
    assert_complete_dsf("out/01.dsf", 3);

    /* Without a selection a run takes all tracks of the source it finds */
    const marker_t markers[] = {
        {MARK_TRACK_START, 0}, {MARK_TRACK_START, DSD64_RATE / FRAME_RATE}
    };
    uint8_t *dsd = make_noise(2 * dsd_frame_bytes(DSD64_RATE, 2), 1);
    write_dff_audio("in.dff", DSD64_RATE, 2, false, dsd, 2, markers, 2);
    free(dsd);
    assert_int_equal(dsdpipe_set_source_dsdiff(pipe, "in.dff"), DSDPIPE_OK);
    assert_int_equal(dsdpipe_run(pipe), DSDPIPE_OK);
    dsdpipe_destroy(pipe);
    assert_complete_dsf("out/01.dsf", 1);
    assert_complete_dsf("out/02.dsf", 1);
}

typedef struct intruder_s {
    dsdpipe_t *pipe;
    int results[4];
} intruder_t;

static int change_pipe(const dsdpipe_progress_t *progress, void *userdata)
{
    (void)progress;
    intruder_t *intruder = userdata;
    intruder->results[0] = dsdpipe_run(intruder->pipe);
    intruder->results[1] = dsdpipe_clear_sinks(intruder->pipe);
    intruder->results[2] = dsdpipe_reset(intruder->pipe);
    intruder->results[3] = add_wav(intruder->pipe, "late");
    return 0;
}

static void test_changes_during_a_run_are_refused(void **state)
{
    (void)state;
    intruder_t intruder = {.pipe = create_pipe(2)};
    dsdpipe_set_progress_callback(intruder.pipe, change_pipe, &intruder);
    assert_int_equal(add_dsf(intruder.pipe, "out"), DSDPIPE_OK);
    assert_int_equal(dsdpipe_run(intruder.pipe), DSDPIPE_OK);
    dsdpipe_destroy(intruder.pipe);
    for (size_t i = 0; i < sizeof(intruder.results) / sizeof(intruder.results[0]); i++) {
        assert_int_equal(intruder.results[i], DSDPIPE_ERROR_ALREADY_RUNNING);
    }
    assert_complete_dsf("out/01.dsf", 2);
}

/* =============================================================================
 * Refused requests
 * ===========================================================================*/

static void test_refused_selection_keeps_the_old_one(void **state)
{
    (void)state;
    static const uint8_t impossible[] = {1, 0};
    uint8_t selected[4];
    size_t count = 0;
    dsdpipe_t *pipe = create_pipe(2);

    assert_int_equal(dsdpipe_select_tracks_str(pipe, "1"), DSDPIPE_OK);
    assert_int_not_equal(dsdpipe_select_tracks_str(pipe, "1,x"), DSDPIPE_OK);
    assert_int_not_equal(dsdpipe_select_tracks(pipe, impossible, 2), DSDPIPE_OK);

    assert_int_equal(dsdpipe_get_selected_tracks(pipe, selected, sizeof(selected), &count),
                     DSDPIPE_OK);
    assert_int_equal(count, 1);
    assert_int_equal(selected[0], 1);
    dsdpipe_destroy(pipe);
}

/** The caller can free the metadata whatever the result is */
static void test_metadata_without_a_source(void **state)
{
    (void)state;
    dsdpipe_metadata_t metadata;
    dsdpipe_t *pipe = dsdpipe_create();
    assert_non_null(pipe);

    memset(&metadata, 0xA5, sizeof(metadata));
    assert_int_equal(dsdpipe_get_album_metadata(pipe, &metadata), DSDPIPE_ERROR_NO_SOURCE);
    dsdpipe_metadata_free(&metadata);
    memset(&metadata, 0xA5, sizeof(metadata));
    assert_int_equal(dsdpipe_get_track_metadata(pipe, 1, &metadata), DSDPIPE_ERROR_NO_SOURCE);
    dsdpipe_metadata_free(&metadata);
    dsdpipe_destroy(pipe);
}

/* =============================================================================
 * ID3 tags
 * ===========================================================================*/

typedef struct tag_s {
    uint8_t data[32768];
    size_t size;
} tag_t;

static void tag_begin(tag_t *tag, uint8_t version)
{
    const uint8_t header[10] = {'I', 'D', '3', version};
    memcpy(tag->data, header, sizeof(header));
    tag->size = sizeof(header);
}

static void tag_set_size(tag_t *tag, uint32_t size)
{
    for (int i = 0; i < 4; i++) {
        tag->data[6 + i] = (uint8_t)(size >> (7 * (3 - i)) & 0x7F);
    }
}

static void tag_end(tag_t *tag)
{
    tag_set_size(tag, (uint32_t)(tag->size - 10));
}

/** Add an ID3v2.3 or v2.4 frame whose header claims a different size than it has */
static void tag_add_claiming(tag_t *tag, const char *id, const char *body, size_t size,
                             uint32_t claimed)
{
    uint8_t *p = tag->data + tag->size;
    const int bits = tag->data[3] == 4 ? 7 : 8;
    assert_true(tag->size + 10 + size <= sizeof(tag->data));
    memcpy(p, id, 4);
    for (int i = 0; i < 4; i++) {
        p[4 + i] = (uint8_t)(claimed >> (bits * (3 - i)) & ((1u << bits) - 1));
    }
    p[8] = p[9] = 0;
    memcpy(p + 10, body, size);
    tag->size += 10 + size;
}

static void tag_add(tag_t *tag, const char *id, const char *body, size_t size)
{
    tag_add_claiming(tag, id, body, size, (uint32_t)size);
}

/** Parse a copy that ends where the data ends, so that a sanitizer sees any over-read */
static void parse(const uint8_t *data, size_t size, dsdpipe_metadata_t *metadata)
{
    uint8_t *copy = malloc(size ? size : 1);
    assert_non_null(copy);
    memcpy(copy, data, size);
    dsdpipe_metadata_init(metadata);
    (void)id3_parse_to_metadata(copy, size, metadata);
    free(copy);
}

#define TEXT(literal) literal, sizeof(literal) - 1

static void test_damaged_tag_keeps_the_readable_frames(void **state)
{
    (void)state;
    static const uint32_t claimed[] = {0, 5000, 0x0FFFFFFF};

    for (uint8_t version = 3; version <= 4; version++) {
        for (size_t i = 0; i < sizeof(claimed) / sizeof(claimed[0]); i++) {
            tag_t tag;
            dsdpipe_metadata_t metadata;
            tag_begin(&tag, version);
            tag_add(&tag, "TIT2", TEXT("\3Title"));
            tag_add_claiming(&tag, "TALB", TEXT("\3Album"), claimed[i]);
            tag_end(&tag);

            parse(tag.data, tag.size, &metadata);
            assert_string_equal(metadata.track_title, "Title");
            assert_null(metadata.album_title);
            dsdpipe_metadata_free(&metadata);
        }
    }
}

static void test_tag_size_beyond_the_data(void **state)
{
    (void)state;
    tag_t tag;
    dsdpipe_metadata_t metadata;
    tag_begin(&tag, 4);
    tag_add(&tag, "TIT2", TEXT("\3Title"));
    tag_set_size(&tag, 0x0FFFFFFF);

    parse(tag.data, tag.size, &metadata);
    assert_string_equal(metadata.track_title, "Title");
    dsdpipe_metadata_free(&metadata);
}

/** Every truncation and every changed byte is survived */
static void test_any_damage_is_survived(void **state)
{
    (void)state;
    static const uint8_t values[] = {0x00, 0x01, 0x7F, 0x80, 0xFF};

    for (uint8_t version = 2; version <= 4; version++) {
        tag_t tag;
        dsdpipe_metadata_t metadata;
        tag_begin(&tag, version);
        if (version == 2) {
            static const char frames[] = "TT2\0\0\6\0Title" "TAL\0\0\7\1\xFF\xFE" "A\0\0\0"
                                         "COM\0\0\11\0eng\0text";
            memcpy(tag.data + tag.size, frames, sizeof(frames) - 1);
            tag.size += sizeof(frames) - 1;
        } else {
            tag_add(&tag, "TIT2", TEXT("\0Title"));
            tag_add(&tag, "TALB", TEXT("\1\xFF\xFE" "A\0l\0\0\0"));
            tag_add(&tag, "TXXX", TEXT("\3name\0value"));
            tag_add(&tag, "COMM", TEXT("\3eng\0text"));
            tag_add(&tag, "TRCK", TEXT("\0" "2/9"));
            tag_add(&tag, "APIC", TEXT("\0image/png\0\3\0data"));
        }
        tag_end(&tag);

        parse(tag.data, tag.size, &metadata);
        assert_string_equal(metadata.track_title, "Title");
        dsdpipe_metadata_free(&metadata);

        for (size_t size = 0; size < tag.size; size++) {
            parse(tag.data, size, &metadata);
            dsdpipe_metadata_free(&metadata);
        }
        for (size_t at = 0; at < tag.size; at++) {
            for (size_t v = 0; v < sizeof(values); v++) {
                uint8_t original = tag.data[at];
                tag.data[at] = values[v];
                parse(tag.data, tag.size, &metadata);
                dsdpipe_metadata_free(&metadata);
                tag.data[at] = original;
            }
        }
    }
}

/** UTF-16 text may end anywhere, also in the middle of a character */
static void test_utf16_without_terminator(void **state)
{
    (void)state;
    static const char text[] = "\1eng\xFF\xFE\0\0\xFF\xFE" "a\0b\0c";

    for (uint8_t version = 3; version <= 4; version++) {
        for (size_t size = 5; size < sizeof(text); size++) {
            tag_t tag;
            dsdpipe_metadata_t metadata;
            tag_begin(&tag, version);
            tag_add(&tag, "TIT2", TEXT("\3Title"));
            tag_add(&tag, "COMM", text, size);
            tag_end(&tag);
            parse(tag.data, tag.size, &metadata);
            assert_string_equal(metadata.track_title, "Title");
            dsdpipe_metadata_free(&metadata);
        }
    }

    tag_t tag;
    dsdpipe_metadata_t metadata;
    tag_begin(&tag, 3);
    tag_add(&tag, "TIT2", TEXT("\1\xFF\xFE" "a\0b\0"));
    tag_add(&tag, "COMM", TEXT("\1eng\xFF\xFE\0\0\xFF\xFE" "c\0d\0"));
    tag_end(&tag);
    parse(tag.data, tag.size, &metadata);
    assert_string_equal(metadata.track_title, "ab");
    assert_string_equal(metadata.track_message, "cd");
    dsdpipe_metadata_free(&metadata);
}

static void test_text_encodings(void **state)
{
    (void)state;
    static const struct {
        const char *body;
        size_t size;
        const char *expected;
    } cases[] = {
        {TEXT("\0Caf\xE9"), "Caf\xC3\xA9"},
        {TEXT("\3Caf\xC3\xA9"), "Caf\xC3\xA9"},
        /* UTF-8 in a frame that claims ISO-8859-1, and the other way around */
        {TEXT("\0Caf\xC3\xA9"), "Caf\xC3\xA9"},
        {TEXT("\3Caf\xE9"), "Caf\xC3\xA9"},
        {TEXT("\3\xEF\xBB\xBF" "A"), "A"},
        {TEXT("\1\xFF\xFE\xE9\0\0\0"), "\xC3\xA9"},
        {TEXT("\1\xFE\xFF\0\xE9\0\0"), "\xC3\xA9"},
        {TEXT("\2\x4E\x2D\0\0"), "\xE4\xB8\xAD"},
        /* A character outside the 16-bit range, and one half of it */
        {TEXT("\1\xFF\xFE\x34\xD8\x1E\xDD\0\0"), "\xF0\x9D\x84\x9E"},
        {TEXT("\1\xFF\xFE\x34\xD8" "A\0\0\0"), "\xEF\xBF\xBD" "A"},
        /* Only the first of several values */
        {TEXT("\3one\0two\0"), "one"},
        {TEXT("\1\xFF\xFE" "1\0\0\0\xFF\xFE" "2\0\0\0"), "1"},
    };

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        tag_t tag;
        dsdpipe_metadata_t metadata;
        tag_begin(&tag, 4);
        tag_add(&tag, "TIT2", cases[i].body, cases[i].size);
        tag_end(&tag);
        parse(tag.data, tag.size, &metadata);
        assert_string_equal(metadata.track_title, cases[i].expected);
        dsdpipe_metadata_free(&metadata);
    }
}

static void test_v22_tag(void **state)
{
    (void)state;
    static const char frames[] = "TT2\0\0\6\0Title" "TRK\0\0\4\0" "2/9" "TYE\0\0\5\0" "1999"
                                 "TPB\0\0\6\0Label" "COM\0\0\11\0eng\0text"
                                 "TXX\0\0\15\0Arranger\0Bob" "TZZ\0\0\2\0x";
    tag_t tag;
    dsdpipe_metadata_t metadata;
    tag_begin(&tag, 2);
    memcpy(tag.data + tag.size, frames, sizeof(frames) - 1);
    tag.size += sizeof(frames) - 1;
    tag_end(&tag);

    parse(tag.data, tag.size, &metadata);
    assert_string_equal(metadata.track_title, "Title");
    assert_int_equal(metadata.track_number, 2);
    assert_int_equal(metadata.track_total, 9);
    assert_int_equal(metadata.year, 1999);
    assert_string_equal(metadata.album_publisher, "Label");
    assert_string_equal(metadata.track_message, "text");
    assert_string_equal(metadata.track_arranger, "Bob");
    assert_string_equal(dsdpipe_metadata_get_tag(&metadata, "TXXX:Arranger"), "Bob");
    dsdpipe_metadata_free(&metadata);
}

/** What the renderer writes is what the parser reads */
static void test_rendered_tag_is_read_back(void **state)
{
    (void)state;
    dsdpipe_metadata_t written, metadata;
    uint8_t *data;
    size_t size;

    dsdpipe_metadata_init(&written);
    written.track_title = sa_strdup("Caf\xC3\xA9 \xE4\xB8\xAD");
    written.album_title = sa_strdup("");
    written.track_arranger = sa_strdup("Arr");
    written.track_message = sa_strdup("Message");
    written.track_total = 12;
    assert_int_equal(dsdpipe_id3_render(&written, 3, &data, &size), DSDPIPE_OK);
    dsdpipe_metadata_free(&written);

    assert_true(size > 10);
    assert_memory_equal(data, "ID3\4\0\0", 6);
    parse(data, size, &metadata);
    free(data);
    assert_string_equal(metadata.track_title, "Caf\xC3\xA9 \xE4\xB8\xAD");
    assert_null(metadata.album_title);
    assert_int_equal(metadata.track_number, 3);
    assert_int_equal(metadata.track_total, 12);
    assert_string_equal(metadata.track_arranger, "Arr");
    assert_string_equal(dsdpipe_metadata_get_tag(&metadata, "TXXX:Comment"), "Message");
    dsdpipe_metadata_free(&metadata);
}

/** Byte for byte, because the parser also accepts tags that players do not */
static void test_id3v23_layout(void **state)
{
    (void)state;
    static const uint8_t expected[] =
        "ID3\3\0\0" "\0\0\0\x42"
        "TIT2" "\0\0\0\x9" "\0\0" "\1\xFF\xFE" "A\0\xE9\0\0\0"
        "TYER" "\0\0\0\6" "\0\0" "\0" "2024\0"
        "TDAT" "\0\0\0\6" "\0\0" "\0" "3112\0"
        "TRCK" "\0\0\0\5" "\0\0" "\0" "3/4";  /* and the zero of the literal */
    dsdpipe_metadata_t metadata;
    uint8_t *data;
    size_t size;

    dsdpipe_metadata_init(&metadata);
    metadata.track_title = sa_strdup("A\xC3\xA9");
    metadata.year = 2024;
    metadata.month = 12;
    metadata.day = 31;
    metadata.track_total = 4;
    assert_int_equal(dsdpipe_id3_render_version(&metadata, 3, 3, &data, &size), DSDPIPE_OK);
    dsdpipe_metadata_free(&metadata);

    assert_int_equal(size, sizeof(expected));
    assert_memory_equal(data, expected, size);
    free(data);
}

static void test_id3v23_is_read_back(void **state)
{
    (void)state;
    static const char *const texts[] = {
        "Plain", "Caf\xC3\xA9", "\xE4\xB8\xAD\xE6\x96\x87", "\xF0\x9D\x84\x9E clef",
    };
    static uint8_t image[300];
    dsdpipe_metadata_t written, metadata;
    uint8_t *data;
    size_t size;

    memcpy(image, "\xFF\xD8\xFF\xE0", 4);
    for (size_t i = 0; i < sizeof(texts) / sizeof(texts[0]); i++) {
        dsdpipe_metadata_init(&written);
        written.track_title = sa_strdup(texts[i]);
        written.track_arranger = sa_strdup(texts[i]);
        written.year = 1999;
        written.month = 2;
        written.day = 28;
        assert_int_equal(dsdpipe_metadata_set_picture(&written, "image/jpeg", image,
                                                      sizeof(image)), DSDPIPE_OK);
        assert_int_equal(dsdpipe_id3_render_version(&written, 1, 3, &data, &size), DSDPIPE_OK);
        dsdpipe_metadata_free(&written);

        parse(data, size, &metadata);
        free(data);
        assert_string_equal(metadata.track_title, texts[i]);
        assert_string_equal(metadata.track_arranger, texts[i]);
        assert_int_equal(metadata.year, 1999);
        assert_int_equal(metadata.month, 2);
        assert_int_equal(metadata.day, 28);
        assert_int_equal(metadata.picture.size, sizeof(image));
        assert_memory_equal(metadata.picture.data, image, sizeof(image));
        dsdpipe_metadata_free(&metadata);
    }
}

/** A title longer than any text buffer passes through every sink */
static void test_long_title(void **state)
{
    (void)state;
    enum { TITLE = 20000 };
    char *body = malloc(TITLE + 1);
    assert_non_null(body);
    body[0] = 3;
    memset(body + 1, 'x', TITLE);
    tag_t tag;
    tag_begin(&tag, 4);
    tag_add(&tag, "TIT2", body, TITLE + 1);
    tag_add(&tag, "TALB", TEXT("\3Album"));
    tag_end(&tag);

    size_t size = dsd_frame_bytes(DSD64_RATE, 2);
    uint8_t *dsd = make_noise(size, 1);
    write_dsf("in.dsf", DSD64_RATE, 2, dsd, size, tag.data, tag.size);
    free(dsd);

    dsdpipe_t *pipe = dsdpipe_create();
    assert_non_null(pipe);
    dsdpipe_set_track_filename_format(pipe, DSDPIPE_TRACK_NUM_ONLY);
    assert_int_equal(dsdpipe_set_source_dsf(pipe, "in.dsf"), DSDPIPE_OK);

    dsdpipe_metadata_t metadata;
    assert_int_equal(dsdpipe_get_track_metadata(pipe, 1, &metadata), DSDPIPE_OK);
    assert_int_equal(strlen(metadata.track_title), TITLE);
    dsdpipe_metadata_free(&metadata);

    sa_max_alloc(TITLE / 2);
    int result = dsdpipe_get_track_metadata(pipe, 1, &metadata);
    sa_max_alloc(INT_MAX);
    assert_int_equal(result, DSDPIPE_ERROR_OUT_OF_MEMORY);
    dsdpipe_metadata_free(&metadata);

    for (size_t i = 0; i < SINK_COUNT; i++) {
        if (sink_available(i)) {
            /* Both kinds of WavPack files have the same name */
            const char *folder = s_sinks[i].add == add_wavpack_float ? "float" : "out";
            assert_int_equal(s_sinks[i].add(pipe, s_sinks[i].track_file ? folder : "text"),
                             DSDPIPE_OK);
        }
    }
    assert_int_equal(add_edit_master(pipe, "master"), DSDPIPE_OK);
    assert_int_equal(dsdpipe_run(pipe), DSDPIPE_OK);
    dsdpipe_destroy(pipe);

    /* The tag written into the DSF output holds the whole title */
    size_t file_size;
    uint8_t *file = read_file("out/01.dsf", &file_size);
    size_t longest = 0, run = 0;
    for (size_t i = 0; i < file_size; i++) {
        run = file[i] == 'x' ? run + 1 : 0;
        longest = run > longest ? run : longest;
    }
    assert_int_equal(longest, TITLE);
    free(file);
    free(body);
}

static unsigned g_warnings;

static void count_warnings(void *context, int level, const char *format, va_list args)
{
    (void)context;
    (void)format;
    (void)args;
    if (level <= SA_LOG_WARNING) {
        g_warnings++;
    }
}

static void test_cut_off_tag_is_logged(void **state)
{
    (void)state;
    size_t size = dsd_frame_bytes(DSD64_RATE, 2);
    uint8_t *dsd = make_noise(size, 1);
    tag_t tag;
    tag_begin(&tag, 4);
    tag_add(&tag, "TIT2", TEXT("\3Title"));
    tag_add(&tag, "TALB", TEXT("\3Album"));
    tag_end(&tag);

    for (size_t missing = 0; missing <= 3; missing += 3) {
        dsdpipe_metadata_t metadata;
        dsdpipe_t *pipe = dsdpipe_create();
        assert_non_null(pipe);
        write_dsf("in.dsf", DSD64_RATE, 2, dsd, size, tag.data, tag.size - missing);

        g_warnings = 0;
        sa_log_set_callback(count_warnings);
        int result = dsdpipe_set_source_dsf(pipe, "in.dsf");
        sa_log_set_callback(sa_log_default_callback);
        assert_int_equal(result, DSDPIPE_OK);
        assert_int_equal(g_warnings, missing ? 1 : 0);

        assert_int_equal(dsdpipe_get_track_metadata(pipe, 1, &metadata), DSDPIPE_OK);
        assert_string_equal(metadata.track_title, "Title");
        dsdpipe_metadata_free(&metadata);
        dsdpipe_destroy(pipe);
    }
    free(dsd);
}

/* =============================================================================
 * Main
 * ===========================================================================*/

#define pipe_test(name) cmocka_unit_test_setup_teardown(name, enter_test_dir, leave_test_dir)

int main(void)
{
    const struct CMUnitTest tests[] = {
        pipe_test(test_output_that_cannot_be_created),
        pipe_test(test_failing_finalize_is_an_error),
#ifndef _WIN32
        pipe_test(test_full_disk_is_an_error),
        pipe_test(test_full_disk_without_padding),
#endif
        pipe_test(test_truncated_source_is_an_error),
        pipe_test(test_impossible_pcm_rates_are_rejected),
        pipe_test(test_cancel_before_a_run),
        pipe_test(test_cancel_from_callback),
        pipe_test(test_callback_result_cancels),
        pipe_test(test_cancel_from_another_thread),
        pipe_test(test_cancel_at_any_moment),
        pipe_test(test_run_again),
        pipe_test(test_changes_during_a_run_are_refused),
        pipe_test(test_refused_selection_keeps_the_old_one),
        cmocka_unit_test(test_metadata_without_a_source),
        cmocka_unit_test(test_damaged_tag_keeps_the_readable_frames),
        cmocka_unit_test(test_tag_size_beyond_the_data),
        cmocka_unit_test(test_any_damage_is_survived),
        cmocka_unit_test(test_utf16_without_terminator),
        cmocka_unit_test(test_text_encodings),
        cmocka_unit_test(test_v22_tag),
        cmocka_unit_test(test_rendered_tag_is_read_back),
        cmocka_unit_test(test_id3v23_layout),
        cmocka_unit_test(test_id3v23_is_read_back),
        pipe_test(test_long_title),
        pipe_test(test_cut_off_tag_is_logged),
    };

    return cmocka_run_group_tests_name("dsdpipe failures", tests, NULL, NULL);
}
