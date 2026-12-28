/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Reads nanopb messages from a socket.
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

#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <pb_decode.h>

#define TINYCSOCKET_IMPLEMENTATION
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 4100)  /* unreferenced formal parameter */
#pragma warning(disable: 4996)  /* deprecated function */
#pragma warning(disable: 4702)  /* unreachable code */
#endif
#include <tinycsocket.h>
#ifdef _MSC_VER
#pragma warning(pop)
#endif

#include "sacd_pb_stream.h"

/* Receives at least one byte, also if signals of the program interrupt the wait */
static bool receive(TcsSocket socket, uint8_t *data, size_t wanted, size_t *received)
{
    TcsResult result;

    do {
        errno = 0;
        result = tcs_receive(socket, data, wanted, 0, received);
    } while (result != TCS_SUCCESS && errno == EINTR);
    return result == TCS_SUCCESS && *received > 0;
}

static bool read_socket(pb_istream_t *stream, pb_byte_t *buf, size_t count)
{
    const TcsSocket socket = (TcsSocket)(uintptr_t)stream->state;
    uint8_t skipped[256];

    while (count > 0) {
        size_t received = 0;
        size_t wanted = count;

        /* nanopb skips unknown fields by reading them into nothing */
        if (!buf && wanted > sizeof(skipped)) {
            wanted = sizeof(skipped);
        }
        if (!receive(socket, buf ? buf : skipped, wanted, &received)) {
            stream->bytes_left = 0;
            return false;
        }
        if (buf) {
            buf += received;
        }
        count -= received;
    }
    return true;
}

pb_istream_t pb_istream_from_tcs_socket(TcsSocket socket)
{
    pb_istream_t stream = {&read_socket, (void *)(uintptr_t)socket, SIZE_MAX};
    return stream;
}
