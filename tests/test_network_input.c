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
 * @brief The client for the sacd_ripper daemon, against a daemon that can misbehave
 *
 * The fake daemon writes the wire format by hand, so it does not share mistakes with the client:
 * protobuf fields, with a zero byte after each message.
 */

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <setjmp.h>
#include <cmocka.h>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include <libsacd/sacd.h>

#include "iso_builder.h"
#include "sacd_input.h"

/* The size of the daemon's read buffer, which it does not check */
#define DAEMON_MAX_SECTORS 256
/* Threads on Windows and macOS have between 512 KB and 1 MB */
#define SMALL_STACK (512 * 1024)

enum { DISC_OPEN = 1, DISC_CLOSE, DISC_READ, DISC_SIZE };

typedef enum {
    BEHAVE,
    INTERRUPT,              /* Sends the client a signal while it waits for a reply */
    SHORT_READS,            /* Returns fewer sectors than requested */
    READ_ERROR,
    TOO_MANY_SECTORS,       /* Claims and sends more than requested */
    RESULT_WITHOUT_DATA,
    WRONG_DATA_SIZE,
    WRONG_TYPE,
    HUGE_LENGTH,            /* Data longer than any reply can be */
    GARBAGE,
    HANG_UP,                /* Closes the connection halfway a reply */
    HANG_UP_IN_AUDIO,       /* As HANG_UP, for the second half of the stereo audio */
    SILENCE,
    NO_DISC,
    EMPTY_DISC,
    IGNORE_CLOSE
} behaviour_t;

typedef struct {
    behaviour_t behaviour;
    const iso_image_t *image;
    int listener;
    pthread_t thread;
    pthread_t client;       /* The thread that starts the daemon */
    char address[32];
    /* What the client did */
    int connections;
    int closes;
    uint32_t largest_request;
} fake_daemon_t;

/* ---- Fake daemon ---- */

static bool receive_varint(int fd, uint64_t *value)
{
    *value = 0;
    for (int shift = 0; shift < 64; shift += 7) {
        uint8_t byte;

        if (recv(fd, &byte, 1, MSG_WAITALL) != 1) {
            return false;
        }
        *value |= (uint64_t)(byte & 0x7F) << shift;
        if (!(byte & 0x80)) {
            return true;
        }
    }
    return false;
}

static bool receive_request(int fd, uint64_t fields[4])
{
    uint64_t tag;

    memset(fields, 0, 4 * sizeof(*fields));
    while (receive_varint(fd, &tag)) {
        if (tag == 0) {
            return true;
        }
        if ((tag & 7) != 0 || tag >> 3 > 3 || !receive_varint(fd, &fields[tag >> 3])) {
            return false;
        }
    }
    return false;
}

static size_t put_varint(uint8_t *out, uint64_t value)
{
    size_t size = 0;

    while (value >= 0x80) {
        out[size++] = (uint8_t)(value | 0x80);
        value >>= 7;
    }
    out[size++] = (uint8_t)value;
    return size;
}

static void send_all(int fd, const uint8_t *data, size_t size)
{
    while (size > 0) {
        const ssize_t sent = send(fd, data, size, MSG_NOSIGNAL);

        if (sent <= 0) {
            return;
        }
        data += sent;
        size -= (size_t)sent;
    }
}

static void send_response(int fd, int type, int64_t result, const uint8_t *data, size_t size)
{
    uint8_t header[32];
    size_t length = 0;

    header[length++] = 1 << 3;
    length += put_varint(header + length, (uint64_t)type);
    header[length++] = 2 << 3;
    length += put_varint(header + length, (uint64_t)result);
    if (data) {
        header[length++] = 3 << 3 | 2;
        length += put_varint(header + length, size);
    }
    send_all(fd, header, length);
    if (data) {
        send_all(fd, data, size);
    }
    header[0] = 0;
    send_all(fd, header, 1);
}

/* Returns false when the daemon ends the connection */
static bool answer_read(fake_daemon_t *daemon, int fd, uint32_t lsn, uint32_t count)
{
    static const uint8_t huge[] = {0x08, 3, 0x10, 1, 0x1A, 0xFF, 0xFF, 0xFF, 0xFF, 0x0F};
    static const uint8_t half[] = {0x08, 3, 0x10, 1, 0x1A, 0x80, 0x10, 1, 2, 3};
    static const uint8_t garbage[] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
                                      0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0};
    const uint8_t *data = iso_sector(daemon->image, 0);

    if (lsn < daemon->image->sectors) {
        data = iso_sector(daemon->image, lsn);
        if (count > daemon->image->sectors - lsn) {
            count = daemon->image->sectors - lsn;
        }
    } else {
        count = 0;
    }

    if (daemon->behaviour == HANG_UP_IN_AUDIO &&
        lsn > (daemon->image->stereo.audio_start + daemon->image->stereo.audio_end) / 2 &&
        lsn <= daemon->image->stereo.audio_end) {
        send_all(fd, half, sizeof(half));
        return false;
    }

    switch (daemon->behaviour) {
    case INTERRUPT:
        usleep(20 * 1000);
        pthread_kill(daemon->client, SIGUSR1);
        usleep(1000);
        break;
    case SHORT_READS:
        count = count > 5 ? 5 : count;
        break;
    case READ_ERROR:
        send_response(fd, DISC_READ, -1, NULL, 0);
        return true;
    case TOO_MANY_SECTORS:
        send_response(fd, DISC_READ, count + 20, iso_sector(daemon->image, 0),
                      (size_t)(count + 20) * ISO_SECTOR);
        return true;
    case RESULT_WITHOUT_DATA:
        send_response(fd, DISC_READ, count, NULL, 0);
        return true;
    case WRONG_DATA_SIZE:
        send_response(fd, DISC_READ, count, data, 100);
        return true;
    case WRONG_TYPE:
        send_response(fd, DISC_SIZE, count, data, (size_t)count * ISO_SECTOR);
        return true;
    case HUGE_LENGTH:
        send_all(fd, huge, sizeof(huge));
        return false;
    case HANG_UP:
        send_all(fd, half, sizeof(half));
        return false;
    case GARBAGE:
        send_all(fd, garbage, sizeof(garbage));
        return true;
    case SILENCE:
        return true;
    default:
        break;
    }
    send_response(fd, DISC_READ, count, data, (size_t)count * ISO_SECTOR);
    return true;
}

static void serve(fake_daemon_t *daemon, int fd)
{
    uint64_t request[4];

    while (receive_request(fd, request)) {
        switch (request[1]) {
        case DISC_OPEN:
            send_response(fd, DISC_OPEN, daemon->behaviour == NO_DISC ? -1 : 0, NULL, 0);
            break;
        case DISC_SIZE:
            send_response(fd, DISC_SIZE,
                          daemon->behaviour == EMPTY_DISC ? 0 : daemon->image->sectors, NULL, 0);
            break;
        case DISC_CLOSE:
            daemon->closes++;
            if (daemon->behaviour != IGNORE_CLOSE) {
                send_response(fd, DISC_CLOSE, 0, NULL, 0);
            }
            break;
        case DISC_READ:
            if (request[3] > daemon->largest_request) {
                daemon->largest_request = (uint32_t)request[3];
            }
            if (!answer_read(daemon, fd, (uint32_t)request[2], (uint32_t)request[3])) {
                return;
            }
            break;
        default:
            return;
        }
    }
}

static void *daemon_main(void *opaque)
{
    fake_daemon_t *daemon = opaque;
    int fd;

    while ((fd = accept(daemon->listener, NULL, NULL)) >= 0) {
        const int on = 1;

        daemon->connections++;
        /* Replies are sent in pieces, which would otherwise wait for each other */
        setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof(on));
        serve(daemon, fd);
        close(fd);
    }
    return NULL;
}

static void start_daemon(fake_daemon_t *daemon, behaviour_t behaviour, const iso_image_t *image)
{
    struct sockaddr_in address = {.sin_family = AF_INET};
    socklen_t size = sizeof(address);

    memset(daemon, 0, sizeof(*daemon));
    daemon->behaviour = behaviour;
    daemon->image = image;
    daemon->client = pthread_self();
    daemon->listener = socket(AF_INET, SOCK_STREAM, 0);
    assert_true(daemon->listener >= 0);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    assert_int_equal(bind(daemon->listener, (struct sockaddr *)&address, sizeof(address)), 0);
    assert_int_equal(listen(daemon->listener, 4), 0);
    assert_int_equal(getsockname(daemon->listener, (struct sockaddr *)&address, &size), 0);
    snprintf(daemon->address, sizeof(daemon->address), "127.0.0.1:%u", ntohs(address.sin_port));
    assert_int_equal(pthread_create(&daemon->thread, NULL, daemon_main, daemon), 0);
}

static void stop_daemon(fake_daemon_t *daemon)
{
    shutdown(daemon->listener, SHUT_RDWR);
    pthread_join(daemon->thread, NULL);
    close(daemon->listener);
}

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
    return 0;
}

static int free_disc(void **state)
{
    (void)state;
    iso_free(&s_image);
    return 0;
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
