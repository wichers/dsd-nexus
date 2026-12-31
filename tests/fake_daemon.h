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
 * @file fake_daemon.h
 * @brief A sacd_ripper daemon on this computer that serves an image and can misbehave
 *
 * It writes the wire format by hand, so it does not share mistakes with the client: protobuf
 * fields, with a zero byte after each message. test_network_input.c compares its good behaviour
 * with the original daemon.
 */

#ifndef TESTS_FAKE_DAEMON_H
#define TESTS_FAKE_DAEMON_H

#include <pthread.h>
#include <stdint.h>

#include "iso_builder.h"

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

/** Its thread shares the image and the counters: read them after stop_daemon() */
typedef struct {
    behaviour_t behaviour;
    const iso_image_t *image;
    int listener;
    pthread_t thread;
    pthread_t client;       /* The thread that starts the daemon */
    char address[32];
    uint32_t last_limit;    /* Most sectors of the previous reply */
    /* What the client did */
    int connections;
    int closes;
    uint32_t largest_request;
} fake_daemon_t;

/** Fails the test if the daemon cannot start. The image must stay until stop_daemon(). */
void start_daemon(fake_daemon_t *daemon, behaviour_t behaviour, const iso_image_t *image);
void stop_daemon(fake_daemon_t *daemon);

#endif /* TESTS_FAKE_DAEMON_H */
