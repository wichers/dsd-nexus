/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Client for the daemon that serves the disc in a PS3 over TCP.
 * Every request and every reply is one Protocol Buffers message of
 * sacd_ripper.proto, followed by a zero byte.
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

#include "sacd_input.h"
#include "sacd_pb_stream.h"

#include <stdbool.h>
#include <string.h>

#include <pb_decode.h>
#include <pb_encode.h>
#include <tinycsocket.h>

#ifndef _WIN32
#include <sys/socket.h>
#endif

#include <libsautil/log.h>
#include <libsautil/mem.h>
#include <libsautil/sa_threads.h>

#include "sacd_ripper.pb.h"

/* The daemon reads into a buffer of this many sectors and does not check the request */
#define MAX_SECTORS_PER_REQUEST 256

#define CONNECT_TIMEOUT_MS 10000
/* Waking up the drive and retrying a damaged spot both take a while */
#ifndef REPLY_TIMEOUT_MS
#define REPLY_TIMEOUT_MS 60000
#endif
#ifndef CLOSE_TIMEOUT_MS
#define CLOSE_TIMEOUT_MS 5000
#endif
/* A server that never hangs up itself must not slow down every close */
#define HANG_UP_TIMEOUT_MS 1000

typedef struct {
    sacd_input_t base;
    TcsSocket sock;
    uint32_t total_sectors;
    bool in_sync;               /* The next byte received starts a reply */
    ServerResponse *response;   /* On the heap: larger than a thread's stack may be */
} sacd_input_network_t;

static once_flag socket_init_once = ONCE_FLAG_INIT;
static bool socket_init_done = false;

static void init_sockets(void)
{
    socket_init_done = tcs_lib_init() == TCS_SUCCESS;
}

/* Sends a request and receives its reply into self->response */
static bool transact(sacd_input_network_t *self, ServerRequest_Type type, uint32_t sector_offset,
                     uint32_t sector_count, ServerResponse_Type expected)
{
    ServerRequest request = ServerRequest_init_zero;
    uint8_t message[ServerRequest_size + 1];
    pb_ostream_t output = pb_ostream_from_buffer(message, ServerRequest_size);
    pb_istream_t input;

    if (!self->in_sync) {
        return false;
    }

    request.type = type;
    request.sector_offset = sector_offset;
    request.sector_count = sector_count;
    if (!pb_encode(&output, ServerRequest_fields, &request)) {
        return false;
    }
    message[output.bytes_written] = 0;

    self->in_sync = false;
    if (tcs_send(self->sock, message, output.bytes_written + 1, TCS_MSG_SENDALL, NULL) !=
        TCS_SUCCESS) {
        sa_log(NULL, SA_LOG_ERROR, "network: cannot send the request\n");
        return false;
    }

    input = pb_istream_from_tcs_socket(self->sock);
    if (!pb_decode_ex(&input, ServerResponse_fields, self->response, PB_DECODE_NULLTERMINATED)) {
        sa_log(NULL, SA_LOG_ERROR, "network: no valid reply: %s\n", PB_GET_ERROR(&input));
        return false;
    }

    if (self->response->type != expected) {
        sa_log(NULL, SA_LOG_ERROR, "network: reply of type %d instead of %d\n",
               (int)self->response->type, (int)expected);
        return false;
    }

    self->in_sync = true;
    return true;
}

static void network_close(sacd_input_t *input)
{
    sacd_input_network_t *self = (sacd_input_network_t *)input;

    if (self->sock != TCS_SOCKET_INVALID) {
        /* The daemon serves one client, so wait until it is done with this one */
        tcs_opt_receive_timeout_set(self->sock, CLOSE_TIMEOUT_MS);
        if (transact(self, ServerRequest_Type_DISC_CLOSE, 0, 0, ServerResponse_Type_DISC_CLOSED)) {
            /* If a client connects before the daemon hangs up, the daemon ends the new
             * connection instead of this one */
            pb_istream_t rest = pb_istream_from_tcs_socket(self->sock);
            pb_byte_t byte;

            tcs_opt_receive_timeout_set(self->sock, HANG_UP_TIMEOUT_MS);
            pb_read(&rest, &byte, 1);
        }
        tcs_close(&self->sock);
    }
    sa_free(self->response);
    sa_free(self);
}

static uint32_t network_total_sectors(sacd_input_t *input)
{
    return ((sacd_input_network_t *)input)->total_sectors;
}

static int network_read_sectors(sacd_input_t *input, uint32_t sector_pos, uint32_t sector_count,
                                uint8_t *buffer, uint32_t *sectors_read)
{
    sacd_input_network_t *self = (sacd_input_network_t *)input;
    const ServerResponse *response = self->response;

    while (*sectors_read < sector_count) {
        uint32_t count = sector_count - *sectors_read;

        if (count > MAX_SECTORS_PER_REQUEST) {
            count = MAX_SECTORS_PER_REQUEST;
        }
        if (!transact(self, ServerRequest_Type_DISC_READ, sector_pos + *sectors_read, count,
                      ServerResponse_Type_DISC_READ)) {
            return SACD_INPUT_ERR_NETWORK;
        }
        if (response->result <= 0) {
            return SACD_INPUT_ERR_READ_FAILED;
        }
        if (response->result > (int64_t)count || !response->has_data ||
            response->data.size != (size_t)response->result * SACD_LSN_SIZE) {
            sa_log(NULL, SA_LOG_ERROR, "network: reply does not match the request\n");
            return SACD_INPUT_ERR_NETWORK;
        }

        memcpy(buffer + (size_t)*sectors_read * SACD_LSN_SIZE, response->data.bytes,
               response->data.size);
        *sectors_read += (uint32_t)response->result;
    }

    return SACD_INPUT_OK;
}

static const sacd_input_ops_t network_input_ops = {
    .close = network_close,
    .read_sectors = network_read_sectors,
    .total_sectors = network_total_sectors,
};

#ifndef _WIN32
static bool wait_until_connected(TcsSocket sock)
{
    struct TcsPool *pool = NULL;
    struct TcsPollEvent event;
    size_t events = 0;
    int error = 0;
    size_t error_size = sizeof(error);
    bool connected = false;

    if (tcs_pool_create(&pool) != TCS_SUCCESS) {
        return false;
    }
    if (tcs_pool_add(pool, sock, NULL, false, true, true) == TCS_SUCCESS &&
        tcs_pool_poll(pool, &event, 1, &events, CONNECT_TIMEOUT_MS) == TCS_SUCCESS) {
        /* The socket is ready as well when the connection is refused */
        connected = tcs_opt_get(sock, SOL_SOCKET, SO_ERROR, &error, &error_size) == TCS_SUCCESS &&
                    error == 0;
    }
    tcs_pool_destroy(&pool);
    return connected;
}
#endif

static bool connect_to(TcsSocket sock, const struct TcsAddress *address)
{
#ifdef _WIN32
    /* The system itself gives up after a reasonable time */
    return tcs_connect(sock, address) == TCS_SUCCESS;
#else
    TcsResult result;

    if (tcs_opt_nonblocking_set(sock, true) != TCS_SUCCESS) {
        return false;
    }
    result = tcs_connect(sock, address);
    if (result != TCS_SUCCESS && (result != TCS_IN_PROGRESS || !wait_until_connected(sock))) {
        return false;
    }
    return tcs_opt_nonblocking_set(sock, false) == TCS_SUCCESS;
#endif
}

static int open_disc(sacd_input_network_t *self, const char *host, uint16_t port)
{
    struct TcsAddress address;
    size_t address_count = 0;

    if (tcs_address_resolve(host, TCS_AF_IP4, &address, 1, &address_count) != TCS_SUCCESS ||
        address_count == 0) {
        sa_log(NULL, SA_LOG_ERROR, "network: unknown host %s\n", host);
        return SACD_INPUT_ERR_NETWORK;
    }
    address.data.ip4.port = port;

    if (tcs_socket_preset(&self->sock, TCS_PRESET_TCP_IP4) != TCS_SUCCESS ||
        !connect_to(self->sock, &address)) {
        sa_log(NULL, SA_LOG_ERROR, "network: cannot connect to %s:%u\n", host, port);
        return SACD_INPUT_ERR_NETWORK;
    }
    tcs_opt_receive_timeout_set(self->sock, REPLY_TIMEOUT_MS);
    self->in_sync = true;

    if (!transact(self, ServerRequest_Type_DISC_OPEN, 0, 0, ServerResponse_Type_DISC_OPENED)) {
        return SACD_INPUT_ERR_NETWORK;
    }
    if (self->response->result != 0) {
        sa_log(NULL, SA_LOG_ERROR, "network: %s:%u cannot open its disc\n", host, port);
        return SACD_INPUT_ERR_OPEN_FAILED;
    }

    if (!transact(self, ServerRequest_Type_DISC_SIZE, 0, 0, ServerResponse_Type_DISC_SIZE)) {
        return SACD_INPUT_ERR_NETWORK;
    }
    if (self->response->result <= 0 || self->response->result > UINT32_MAX) {
        sa_log(NULL, SA_LOG_ERROR, "network: %s:%u reports no disc size\n", host, port);
        return SACD_INPUT_ERR_OPEN_FAILED;
    }
    self->total_sectors = (uint32_t)self->response->result;
    return SACD_INPUT_OK;
}

int sacd_input_open_network(const char *host, uint16_t port, sacd_input_t **out)
{
    sacd_input_network_t *self;
    int ret;

    if (!host || !out) {
        return SACD_INPUT_ERR_INVALID_ARG;
    }
    *out = NULL;

    call_once(&socket_init_once, init_sockets);
    if (!socket_init_done) {
        sa_log(NULL, SA_LOG_ERROR, "network: sockets are not available\n");
        return SACD_INPUT_ERR_NETWORK;
    }

    self = (sacd_input_network_t *)sa_calloc(1, sizeof(*self));
    if (!self) {
        return SACD_INPUT_ERR_OUT_OF_MEMORY;
    }
    self->base.ops = &network_input_ops;
    self->sock = TCS_SOCKET_INVALID;
    self->response = (ServerResponse *)sa_malloc(sizeof(*self->response));

    ret = self->response ? open_disc(self, host, port) : SACD_INPUT_ERR_OUT_OF_MEMORY;
    if (ret != SACD_INPUT_OK) {
        network_close(&self->base);
        return ret;
    }

    *out = &self->base;
    return SACD_INPUT_OK;
}
