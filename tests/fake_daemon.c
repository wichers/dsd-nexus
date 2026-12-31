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

#include "fake_daemon.h"

#include <stdarg.h>
#include <stddef.h>
#include <setjmp.h>
#include <cmocka.h>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define MAX_SECTORS_PER_REPLY 512

enum { DISC_OPEN = 1, DISC_CLOSE, DISC_READ, DISC_SIZE };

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

/* The original decrypts the audio areas, so a reply has sectors inside or outside of them, not
 * both. After the last area it forgets to set the limit. */
static uint32_t limit_count(fake_daemon_t *daemon, uint32_t lsn, uint32_t count)
{
    const iso_area_layout_t *const areas[] = {&daemon->image->stereo, &daemon->image->multichannel};
    uint32_t limit = daemon->last_limit;

    for (int i = 0; i < 2; i++) {
        if (areas[i]->audio_end == 0) {
            continue;
        }
        if (lsn < areas[i]->audio_start) {
            limit = areas[i]->audio_start - lsn;
            break;
        }
        if (lsn <= areas[i]->audio_end) {
            limit = areas[i]->audio_end + 1 - lsn;
            break;
        }
    }
    if (limit > MAX_SECTORS_PER_REPLY) {
        limit = MAX_SECTORS_PER_REPLY;
    }
    daemon->last_limit = count < limit ? count : limit;
    return daemon->last_limit;
}

/* Returns false when the daemon ends the connection */
static bool answer_read(fake_daemon_t *daemon, int fd, uint32_t lsn, uint32_t count)
{
    static const uint8_t huge[] = {0x08, 3, 0x10, 1, 0x1A, 0xFF, 0xFF, 0xFF, 0xFF, 0x0F};
    static const uint8_t half[] = {0x08, 3, 0x10, 1, 0x1A, 0x80, 0x10, 1, 2, 3};
    static const uint8_t garbage[] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
                                      0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0};
    const uint8_t *data = iso_sector(daemon->image, 0);

    count = limit_count(daemon, lsn, count);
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
    send_response(fd, DISC_READ, count, count > 0 ? data : NULL, (size_t)count * ISO_SECTOR);
    return true;
}

static void serve(fake_daemon_t *daemon, int fd)
{
    uint64_t request[4];
    bool is_open = false;

    while (receive_request(fd, request)) {
        if (!is_open && (request[1] == DISC_SIZE || request[1] == DISC_READ)) {
            send_response(fd, (int)request[1], -1, NULL, 0);
            continue;
        }
        switch (request[1]) {
        case DISC_OPEN:
            is_open = daemon->behaviour != NO_DISC;
            daemon->last_limit = 0;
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
                return;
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

void start_daemon(fake_daemon_t *daemon, behaviour_t behaviour, const iso_image_t *image)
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

void stop_daemon(fake_daemon_t *daemon)
{
    shutdown(daemon->listener, SHUT_RDWR);
    pthread_join(daemon->thread, NULL);
    close(daemon->listener);
}
