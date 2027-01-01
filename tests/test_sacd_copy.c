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
 * @file test_sacd_copy.c
 * @brief Copying a disc to an image, and reading the image while it is written
 */

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <setjmp.h>
#include <cmocka.h>

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef __linux__
#include <unistd.h>
#endif

#include <libsautil/sa_path.h>
#include <libsautil/sa_threads.h>

#include "gated_input.h"
#include "iso_builder.h"

#define ISO "copy.iso"
#define PART ISO ".part"
#define NO_TIMEOUT 60000

static const iso_track_t s_tracks[] = {{.frames = 600, .title = "Long"}};
static iso_disc_t s_disc;
static iso_image_t s_image;

/* A disc with both areas; the DSD stereo audio alone is longer than several reads of the copy */
static int build_disc(void **state)
{
    (void)state;
    iso_default_disc(&s_disc, FRAME_FORMAT_DSD_3_IN_14);
    s_disc.stereo.tracks = s_tracks;
    s_disc.stereo.track_count = 1;
    s_disc.multichannel = s_disc.stereo;
    s_disc.multichannel.channels = 5;
    s_disc.multichannel.format = FRAME_FORMAT_DST;
    s_disc.multichannel.opaque = &s_disc.multichannel;
    iso_build(&s_disc, &s_image);
    return 0;
}

static int free_disc(void **state)
{
    (void)state;
    iso_free(&s_image);
    return 0;
}

static int remove_files(void **state)
{
    (void)state;
    remove(ISO);
    remove(PART);
    return 0;
}

/* Holds back the second half of the stereo audio, and so all that comes after it */
static gate_t *hold_second_half(void)
{
    const uint32_t middle = s_image.stereo.audio_start +
                            (s_image.stereo.audio_end - s_image.stereo.audio_start) / 2;

    return gate_create(&s_image, middle, s_image.stereo.audio_end);
}

static void assert_image(const char *path)
{
    const size_t size = (size_t)s_image.sectors * ISO_SECTOR;
    uint8_t *data = malloc(size + 1);
    FILE *file = fopen(path, "rb");

    assert_non_null(file);
    assert_int_equal(fread(data, 1, size + 1, file), size);
    fclose(file);
    assert_memory_equal(data, s_image.data, size);
    free(data);
}

static void write_old_image(void)
{
    FILE *file = fopen(ISO, "wb");

    assert_non_null(file);
    fputs("old", file);
    fclose(file);
}

static void assert_old_image(void)
{
    char text[8] = "";
    FILE *file = fopen(ISO, "rb");

    assert_non_null(file);
    assert_int_equal(fread(text, 1, sizeof(text), file), 3);
    fclose(file);
    assert_string_equal(text, "old");
    assert_false(sa_path_exists(PART));
}

/* ---- Reading on a thread ---- */

typedef struct {
    sacd_t *disc;
    channel_t area;
    thrd_t thread;
    atomic_uint frames;     /* That are right */
    int result;             /* Of the first frame that is not */
} player_t;

static int play(void *arg)
{
    player_t *player = arg;
    const iso_area_t *area = player->area == TWO_CHANNEL ? &s_disc.stereo : &s_disc.multichannel;
    uint8_t *data = malloc(SACD_MAX_DST_SIZE);
    uint8_t *expected = malloc(SACD_MAX_DST_SIZE);

    for (uint32_t frame = 0; frame < s_tracks[0].frames; frame++) {
        const size_t size = iso_pattern_frame(area->opaque, frame, expected);
        uint32_t count = 1;
        uint16_t length = 0;

        player->result = sacd_get_sound_data(player->disc, data, frame, &count, &length);
        if (player->result != SACD_OK || length != size || memcmp(data, expected, size) != 0) {
            break;
        }
        atomic_fetch_add(&player->frames, 1);
    }
    free(expected);
    free(data);
    return 0;
}

static sacd_t *open_image(sacd_copy_t *copy, channel_t area)
{
    sacd_t *disc = sacd_create();
    sacd_input_t *input = sacd_copy_open_input(copy);

    assert_non_null(input);
    assert_int_equal(sacd_init_input(disc, input, 1, 1), SACD_OK);
    assert_int_equal(sacd_select_channel_type(disc, area), SACD_OK);
    return disc;
}

static void start_player(player_t *player, sacd_t *disc, channel_t area)
{
    memset(player, 0, sizeof(*player));
    player->disc = disc;
    player->area = area;
    assert_int_equal(thrd_create(&player->thread, play, player), thrd_success);
}

static void end_player(player_t *player)
{
    thrd_join(player->thread, NULL);
    sacd_destroy(player->disc);
}

/* ---- Tests ---- */

static void test_copy_is_equal(void **state)
{
    gate_t *gate = gate_create(&s_image, UINT32_MAX, 0);
    uint32_t done = 0, total = 0;

    (void)state;
    write_old_image();
    sacd_copy_t *copy = sacd_copy_start(gate_open_disc(gate), ISO);
    assert_non_null(copy);
    assert_int_equal(sacd_copy_wait(copy, NO_TIMEOUT), SACD_COPY_COMPLETE);
    assert_int_equal(gate_count_discs(gate), 0);
    sacd_copy_get_progress(copy, &done, &total);
    assert_int_equal(done, s_image.sectors);
    assert_int_equal(total, s_image.sectors);
    assert_string_equal(sacd_copy_get_error(copy), "");
    assert_image(ISO);
    assert_false(sa_path_exists(PART));

    /* Too late */
    sacd_copy_cancel(copy);
    assert_int_equal(sacd_copy_wait(copy, 0), SACD_COPY_COMPLETE);
    sacd_copy_destroy(copy);
    assert_image(ISO);
    gate_destroy(gate);
}

/* The areas can be opened and played before their audio is copied */
static void test_reads_while_copying(void **state)
{
    gate_t *gate = hold_second_half();
    player_t stereo, multichannel;
    uint32_t done = 0, total = 0;

    (void)state;
    sacd_copy_t *copy = sacd_copy_start(gate_open_disc(gate), ISO);
    start_player(&stereo, open_image(copy, TWO_CHANNEL), TWO_CHANNEL);
    start_player(&multichannel, open_image(copy, MULTI_CHANNEL), MULTI_CHANNEL);
    gate_wait_for_read(gate);
    while (atomic_load(&stereo.frames) == 0) {
        thrd_yield();
    }
    assert_int_equal(sacd_copy_wait(copy, 1), SACD_COPY_RUNNING);
    sacd_copy_get_progress(copy, &done, &total);
    assert_true(done > 0 && done < total);
    assert_int_equal(atomic_load(&multichannel.frames), 0);
    assert_false(sa_path_exists(ISO));

    gate_open(gate);
    end_player(&stereo);
    end_player(&multichannel);
    assert_int_equal(atomic_load(&stereo.frames), s_tracks[0].frames);
    assert_int_equal(atomic_load(&multichannel.frames), s_tracks[0].frames);
    assert_int_equal(sacd_copy_wait(copy, NO_TIMEOUT), SACD_COPY_COMPLETE);
    sacd_copy_destroy(copy);
    assert_image(ISO);
    gate_destroy(gate);
}

static void test_failed_read(void **state)
{
    gate_t *gate = hold_second_half();
    player_t player;

    (void)state;
    write_old_image();
    sacd_copy_t *copy = sacd_copy_start(gate_open_disc(gate), ISO);
    start_player(&player, open_image(copy, MULTI_CHANNEL), MULTI_CHANNEL);
    gate_wait_for_read(gate);
    gate_fail(gate);
    assert_int_equal(sacd_copy_wait(copy, NO_TIMEOUT), SACD_COPY_FAILED);
    assert_true(strlen(sacd_copy_get_error(copy)) > 0);
    assert_int_equal(gate_count_discs(gate), 0);
    end_player(&player);
    assert_int_equal(atomic_load(&player.frames), 0);
    assert_int_equal(player.result, SACD_SOURCE_LOST);
    assert_old_image();

    /* The old image is not taken for the copy */
    sacd_t *disc = sacd_create();
    assert_int_not_equal(sacd_init_input(disc, sacd_copy_open_input(copy), 1, 1), SACD_OK);
    sacd_destroy(disc);
    sacd_copy_destroy(copy);
    gate_destroy(gate);
}

static void test_cancel(void **state)
{
    gate_t *gate = hold_second_half();
    player_t player;

    (void)state;
    write_old_image();
    sacd_copy_t *copy = sacd_copy_start(gate_open_disc(gate), ISO);
    start_player(&player, open_image(copy, MULTI_CHANNEL), MULTI_CHANNEL);
    gate_wait_for_read(gate);
    sacd_copy_cancel(copy);
    /* It does not wait for the drive */
    end_player(&player);
    assert_int_equal(player.result, SACD_SOURCE_LOST);
    assert_int_equal(sacd_copy_wait(copy, 0), SACD_COPY_RUNNING);

    gate_open(gate);
    assert_int_equal(sacd_copy_wait(copy, NO_TIMEOUT), SACD_COPY_CANCELLED);
    assert_string_equal(sacd_copy_get_error(copy), "");
    assert_old_image();
    sacd_copy_destroy(copy);
    gate_destroy(gate);
}

static bool is_set(void *arg)
{
    return atomic_load((atomic_bool *)arg);
}

static void test_interrupted_read(void **state)
{
    gate_t *gate = hold_second_half();
    atomic_bool stop;
    player_t player;
    sacd_t *disc = sacd_create();

    (void)state;
    atomic_init(&stop, false);
    sacd_copy_t *copy = sacd_copy_start(gate_open_disc(gate), ISO);
    sacd_input_t *input = sacd_copy_open_input(copy);
    sacd_input_set_interrupt(input, is_set, &stop);
    assert_int_equal(sacd_init_input(disc, input, 1, 1), SACD_OK);
    start_player(&player, disc, MULTI_CHANNEL);
    gate_wait_for_read(gate);
    atomic_store(&stop, true);
    thrd_join(player.thread, NULL);
    assert_int_equal(player.result, SACD_SOURCE_LOST);

    /* The disc can be read on */
    atomic_store(&stop, false);
    gate_open(gate);
    start_player(&player, disc, MULTI_CHANNEL);
    end_player(&player);
    assert_int_equal(atomic_load(&player.frames), s_tracks[0].frames);
    assert_int_equal(sacd_copy_wait(copy, NO_TIMEOUT), SACD_COPY_COMPLETE);
    sacd_copy_destroy(copy);
    assert_image(ISO);
    gate_destroy(gate);
}

static void test_output_that_cannot_be_written(void **state)
{
    gate_t *gate = gate_create(&s_image, UINT32_MAX, 0);

    (void)state;
    sacd_copy_t *copy = sacd_copy_start(gate_open_disc(gate), "missing/copy.iso");
    assert_int_equal(sacd_copy_wait(copy, 0), SACD_COPY_FAILED);
    assert_true(strlen(sacd_copy_get_error(copy)) > 0);
    assert_int_equal(gate_count_discs(gate), 0);
    sacd_copy_destroy(copy);

#ifdef __linux__
    /* A disk that is full */
    write_old_image();
    assert_int_equal(symlink("/dev/full", PART), 0);
    copy = sacd_copy_start(gate_open_disc(gate), ISO);
    assert_int_equal(sacd_copy_wait(copy, NO_TIMEOUT), SACD_COPY_FAILED);
    sacd_copy_destroy(copy);
    assert_old_image();
#endif
    gate_destroy(gate);
}

/* The user can move the image when nothing reads it, also on Windows */
static void test_reads_after_copying(void **state)
{
    gate_t *gate = gate_create(&s_image, UINT32_MAX, 0);
    player_t player;

    (void)state;
    sacd_copy_t *copy = sacd_copy_start(gate_open_disc(gate), ISO);
    assert_int_equal(sacd_copy_wait(copy, NO_TIMEOUT), SACD_COPY_COMPLETE);
    for (int i = 0; i < 2; i++) {
        start_player(&player, open_image(copy, MULTI_CHANNEL), MULTI_CHANNEL);
        end_player(&player);
        assert_int_equal(atomic_load(&player.frames), s_tracks[0].frames);
        assert_int_equal(rename(ISO, "moved.iso"), 0);
        assert_int_equal(rename("moved.iso", ISO), 0);
    }
    sacd_copy_destroy(copy);
    gate_destroy(gate);
}

int main(void)
{
    const struct CMUnitTest tests[] = {
        cmocka_unit_test_teardown(test_copy_is_equal, remove_files),
        cmocka_unit_test_teardown(test_reads_while_copying, remove_files),
        cmocka_unit_test_teardown(test_failed_read, remove_files),
        cmocka_unit_test_teardown(test_cancel, remove_files),
        cmocka_unit_test_teardown(test_interrupted_read, remove_files),
        cmocka_unit_test_teardown(test_output_that_cannot_be_written, remove_files),
        cmocka_unit_test_teardown(test_reads_after_copying, remove_files),
    };

    return cmocka_run_group_tests(tests, build_disc, free_disc);
}
