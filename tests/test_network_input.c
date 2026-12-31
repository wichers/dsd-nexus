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
 * @file test_network_input.c
 * @brief The client for the sacd_ripper daemon, against the original and one that can misbehave
 */

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <setjmp.h>
#include <cmocka.h>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include <libsacd/sacd.h>

#include "fake_daemon.h"
#include "iso_builder.h"
#include "ripper_daemon.h"
#include "sacd_input.h"

/* The size of the daemon's read buffer, which it does not check */
#define DAEMON_MAX_SECTORS 256
/* Threads on Windows and macOS have between 512 KB and 1 MB */
#define SMALL_STACK (512 * 1024)
#define ISO_PATH "disc.iso"

/* ---- Tests ---- */

static iso_disc_t s_disc;
static iso_image_t s_image;

static int build_disc(void **state)
{
    static const iso_track_t track = {.frames = 300, .title = "From the network"};

    (void)state;
    iso_default_disc(&s_disc, FRAME_FORMAT_DST);
    s_disc.stereo.tracks = &track;
    s_disc.stereo.track_count = 1;
    iso_build(&s_disc, &s_image);
    return iso_write(&s_image, ISO_PATH, 0, 0) ? 0 : -1;
}

static int free_disc(void **state)
{
    (void)state;
    iso_free(&s_image);
    return remove(ISO_PATH);
}

typedef struct {
    const char *address;
    int init_result;
    int bad_frames;
} play_t;

static void *play_disc(void *opaque)
{
    play_t *play = opaque;
    sacd_t *ctx = sacd_create();
    uint8_t *data = malloc(SACD_MAX_DST_SIZE);
    uint8_t *expected = malloc(SACD_MAX_DST_SIZE);

    play->init_result = sacd_init(ctx, play->address, 1, 1);
    if (play->init_result == SACD_OK) {
        for (uint32_t frame = 0; frame < s_image.stereo.total_frames; frame++) {
            const size_t size = iso_pattern_frame(&s_disc.stereo, frame, expected);
            uint32_t count = 1;
            uint16_t length = 0;

            if (sacd_get_sound_data(ctx, data, frame, &count, &length) != SACD_OK ||
                length != size || memcmp(data, expected, size) != 0) {
                play->bad_frames++;
            }
        }
    }
    sacd_destroy(ctx);
    free(expected);
    free(data);
    return NULL;
}

static void play_on_small_stack(behaviour_t behaviour, fake_daemon_t *daemon)
{
    play_t play = {.address = daemon->address};
    pthread_attr_t attributes;
    pthread_t thread;

    start_daemon(daemon, behaviour, &s_image);
    pthread_attr_init(&attributes);
    assert_int_equal(pthread_attr_setstacksize(&attributes, SMALL_STACK), 0);
    assert_int_equal(pthread_create(&thread, &attributes, play_disc, &play), 0);
    pthread_join(thread, NULL);
    pthread_attr_destroy(&attributes);
    stop_daemon(daemon);

    assert_int_equal(play.init_result, SACD_OK);
    assert_int_equal(play.bad_frames, 0);
    assert_int_equal(daemon->connections, 1);
    assert_int_equal(daemon->closes, 1);
}

static void test_plays_disc_on_small_stack(void **state)
{
    fake_daemon_t daemon;

    (void)state;
    play_on_small_stack(BEHAVE, &daemon);
}

static void test_plays_disc_of_the_original_daemon(void **state)
{
    ripper_daemon_t daemon;
    play_t play = {0};

    (void)state;
    start_ripper_daemon(&daemon, ISO_PATH);
    play.address = daemon.address;
    play_disc(&play);
    stop_ripper_daemon(&daemon);
    assert_int_equal(play.init_result, SACD_OK);
    assert_int_equal(play.bad_frames, 0);
}

/* The original closes the connection of a client that comes while it still ends the previous one */
static void test_connects_again_at_once(void **state)
{
    ripper_daemon_t daemon;
    int failures = 0;

    (void)state;
    start_ripper_daemon(&daemon, ISO_PATH);
    for (int i = 0; i < 500; i++) {
        sacd_input_t *input = NULL;

        failures += sacd_input_open(daemon.address, &input) != SACD_INPUT_OK;
        sacd_input_close(input);
    }
    stop_ripper_daemon(&daemon);
    assert_int_equal(failures, 0);
}

/* Sends requests and receives until the daemon hangs up */
static uint8_t *talk(const char *address, const uint8_t *requests, size_t size, size_t *received)
{
    const size_t capacity = 8 * 1024 * 1024;
    struct sockaddr_in to = {.sin_family = AF_INET};
    uint8_t *replies = malloc(capacity);
    const int fd = socket(AF_INET, SOCK_STREAM, 0);
    ssize_t count;

    assert_non_null(replies);
    to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    to.sin_port = htons((uint16_t)atoi(strchr(address, ':') + 1));
    assert_int_equal(connect(fd, (struct sockaddr *)&to, sizeof(to)), 0);
    assert_int_equal(send(fd, requests, size, 0), size);
    *received = 0;
    while ((count = recv(fd, replies + *received, capacity - *received, 0)) > 0) {
        *received += (size_t)count;
    }
    close(fd);
    return replies;
}

static size_t put_number(uint8_t *out, uint32_t value)
{
    size_t size = 0;

    for (; value >= 0x80; value >>= 7) {
        out[size++] = (uint8_t)(value | 0x80);
    }
    out[size++] = (uint8_t)value;
    return size;
}

/* The tests of a daemon that misbehaves only mean something if the rest of it is right */
static void test_fake_daemon_answers_like_the_original(void **state)
{
    const uint32_t audio = s_image.stereo.audio_start;
    const uint32_t end = s_image.stereo.audio_end;
    const uint32_t requests[][3] = {
        {4, 0, 0}, {3, 510, 1}, {1, 0, 0}, {4, 0, 0}, {3, 510, 1}, {3, 0, 256}, {3, 0, 300},
        {3, audio - 3, 10}, {3, audio, 5}, {3, audio + 1, 256}, {3, end - 1, 7}, {3, end, 1},
        {3, end + 1, 4}, {3, 510, 8}, {3, end + 1, 20}, {3, s_image.sectors - 1, 5},
        {3, s_image.sectors, 1}, {3, 510, 0}, {2, 0, 0}
    };
    uint8_t message[512];
    size_t size = 0, fake_size, original_size;
    uint8_t *fake_replies, *original_replies;
    fake_daemon_t fake;
    ripper_daemon_t original;

    (void)state;
    for (size_t i = 0; i < sizeof(requests) / sizeof(requests[0]); i++) {
        for (int field = 0; field < 3; field++) {
            message[size++] = (uint8_t)((field + 1) << 3);
            size += put_number(message + size, requests[i][field]);
        }
        message[size++] = 0;
    }

    start_daemon(&fake, BEHAVE, &s_image);
    fake_replies = talk(fake.address, message, size, &fake_size);
    stop_daemon(&fake);
    start_ripper_daemon(&original, ISO_PATH);
    original_replies = talk(original.address, message, size, &original_size);
    stop_ripper_daemon(&original);

    assert_true(original_size > 500 * ISO_SECTOR);
    assert_int_equal(fake_size, original_size);
    assert_memory_equal(fake_replies, original_replies, original_size);
    free(fake_replies);
    free(original_replies);
}

static void test_continues_after_short_reads(void **state)
{
    fake_daemon_t daemon;

    (void)state;
    play_on_small_stack(SHORT_READS, &daemon);
}

static void test_never_requests_more_than_the_daemon_can_hold(void **state)
{
    fake_daemon_t daemon;
    sacd_input_t *input = NULL;
    uint8_t *data = malloc((size_t)s_image.sectors * ISO_SECTOR);
    uint32_t sectors_read = 0;

    (void)state;
    assert_true(s_image.sectors > DAEMON_MAX_SECTORS);
    start_daemon(&daemon, BEHAVE, &s_image);
    assert_int_equal(sacd_input_open(daemon.address, &input), SACD_INPUT_OK);
    assert_int_equal(sacd_input_total_sectors(input), s_image.sectors);
    assert_int_equal(sacd_input_read_sectors(input, 0, s_image.sectors, data, &sectors_read),
                     SACD_INPUT_OK);
    assert_int_equal(sectors_read, s_image.sectors);
    assert_memory_equal(data, s_image.data, (size_t)s_image.sectors * ISO_SECTOR);
    sacd_input_close(input);
    stop_daemon(&daemon);
    assert_true(daemon.largest_request <= DAEMON_MAX_SECTORS);
    free(data);
}

static void ignore_signal(int number)
{
    (void)number;
}

/* A program may handle signals on the thread that reads */
static void test_signals_do_not_end_the_connection(void **state)
{
    struct sigaction action = {.sa_handler = ignore_signal};
    struct sigaction before;
    fake_daemon_t daemon;
    sacd_input_t *input = NULL;
    uint8_t data[ISO_SECTOR];

    (void)state;
    assert_int_equal(sigaction(SIGUSR1, &action, &before), 0);
    start_daemon(&daemon, INTERRUPT, &s_image);
    assert_int_equal(sacd_input_open(daemon.address, &input), SACD_INPUT_OK);
    for (uint32_t lsn = 510; lsn < 513; lsn++) {
        uint32_t sectors_read = 0;

        assert_int_equal(sacd_input_read_sectors(input, lsn, 1, data, &sectors_read),
                         SACD_INPUT_OK);
        assert_memory_equal(data, iso_sector(&s_image, lsn), ISO_SECTOR);
    }
    sacd_input_close(input);
    stop_daemon(&daemon);
    assert_int_equal(sigaction(SIGUSR1, &before, NULL), 0);
}

static void test_bad_replies_are_errors(void **state)
{
    static const behaviour_t behaviours[] = {
        READ_ERROR, TOO_MANY_SECTORS, RESULT_WITHOUT_DATA, WRONG_DATA_SIZE, WRONG_TYPE,
        HUGE_LENGTH, GARBAGE, HANG_UP, SILENCE
    };

    (void)state;
    for (size_t i = 0; i < sizeof(behaviours) / sizeof(behaviours[0]); i++) {
        fake_daemon_t daemon;
        sacd_input_t *input = NULL;
        /* On the heap at its exact size, so ASan sees a reply that does not fit */
        uint8_t *data = malloc(3 * ISO_SECTOR);
        uint32_t sectors_read = 99;

        start_daemon(&daemon, behaviours[i], &s_image);
        assert_int_equal(sacd_input_open(daemon.address, &input), SACD_INPUT_OK);
        assert_int_not_equal(sacd_input_read_sectors(input, 510, 3, data, &sectors_read),
                             SACD_INPUT_OK);
        assert_int_equal(sectors_read, 0);
        /* The input is still safe to use and to close */
        assert_int_not_equal(sacd_input_read_sectors(input, 510, 3, data, &sectors_read),
                             SACD_INPUT_OK);
        sacd_input_close(input);
        stop_daemon(&daemon);
        free(data);
    }
}

/* Unlike a sector that cannot be read, this concerns every frame that comes after it */
static void test_lost_connection(void **state)
{
    fake_daemon_t daemon;
    sacd_t *ctx = sacd_create();
    uint8_t *data = malloc(SACD_MAX_DST_SIZE);
    uint32_t good = 0;
    int result;

    (void)state;
    start_daemon(&daemon, HANG_UP_IN_AUDIO, &s_image);
    assert_int_equal(sacd_init(ctx, daemon.address, 1, 1), SACD_OK);
    for (uint32_t frame = 0; frame < s_image.stereo.total_frames; frame++) {
        uint32_t count = 1;
        uint16_t length;

        result = sacd_get_sound_data(ctx, data, frame, &count, &length);
        if (result == SACD_OK) {
            assert_int_equal(frame, good++);
        } else {
            assert_int_equal(result, SACD_SOURCE_LOST);
        }
    }
    assert_true(good > 0 && good < s_image.stereo.total_frames);
    sacd_destroy(ctx);
    stop_daemon(&daemon);
    free(data);
}

static void test_failed_open(void **state)
{
    static const behaviour_t behaviours[] = {NO_DISC, EMPTY_DISC};
    fake_daemon_t daemon;
    sacd_t *ctx = sacd_create();

    (void)state;
    for (size_t i = 0; i < sizeof(behaviours) / sizeof(behaviours[0]); i++) {
        start_daemon(&daemon, behaviours[i], &s_image);
        assert_int_equal(sacd_init(ctx, daemon.address, 1, 1), SACD_IO_ERROR);
        stop_daemon(&daemon);
        assert_int_equal(daemon.closes, 1);
    }

    /* Nothing listens on this port any more */
    assert_int_equal(sacd_init(ctx, daemon.address, 1, 1), SACD_IO_ERROR);
    sacd_destroy(ctx);
}

static void test_close_does_not_wait_forever(void **state)
{
    fake_daemon_t daemon;
    sacd_input_t *input = NULL;

    (void)state;
    start_daemon(&daemon, IGNORE_CLOSE, &s_image);
    assert_int_equal(sacd_input_open(daemon.address, &input), SACD_INPUT_OK);
    sacd_input_close(input);
    stop_daemon(&daemon);
    assert_int_equal(daemon.closes, 1);
}

int main(void)
{
    const struct CMUnitTest tests[] = {
        cmocka_unit_test(test_fake_daemon_answers_like_the_original),
        cmocka_unit_test(test_plays_disc_of_the_original_daemon),
        cmocka_unit_test(test_connects_again_at_once),
        cmocka_unit_test(test_plays_disc_on_small_stack),
        cmocka_unit_test(test_continues_after_short_reads),
        cmocka_unit_test(test_never_requests_more_than_the_daemon_can_hold),
        cmocka_unit_test(test_signals_do_not_end_the_connection),
        cmocka_unit_test(test_bad_replies_are_errors),
        cmocka_unit_test(test_lost_connection),
        cmocka_unit_test(test_failed_open),
        cmocka_unit_test(test_close_does_not_wait_forever),
    };

    return cmocka_run_group_tests(tests, build_disc, free_disc);
}
