/**
 * SACD Ripper daemon for the tests of DSD-Nexus
 * Copyright (c) 2026 Alexander Wichers
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, see <https://www.gnu.org/licenses/>.
 */

/**
 * @file daemon.c
 * @brief The daemon of SACD Ripper, for an image file instead of the disc in a PS3
 *
 * Usage: sacd_ripper_daemon <image>. Prints its address, 127.0.0.1:<port>, and serves the image
 * until it is killed. The image has sectors of 2048 bytes.
 */

#include <stdio.h>
#include <stdlib.h>

#include <net/net.h>
#include <sys/thread.h>

#include <logging.h>
#include <sacd_reader.h>
#include <scarletbook_read.h>

#include "exit_handler.h"

static const char *s_image;

/* On any free port, for this computer only, instead of port 2002 for the whole network */
static int bind_to_free_port(int fd, struct sockaddr *address, socklen_t size)
{
    struct sockaddr_in *in = (struct sockaddr_in *)address;

    in->sin_port = 0;
    in->sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    return bind(fd, address, size) == 0 ? getsockname(fd, address, &size) : -1;
}

static int listen_and_tell(int fd, int backlog)
{
    struct sockaddr_in address;
    socklen_t size = sizeof(address);
    const int ret = listen(fd, backlog);

    if (ret == 0 && getsockname(fd, (struct sockaddr *)&address, &size) == 0) {
        printf("127.0.0.1:%u\n", ntohs(address.sin_port));
        fflush(stdout);
    }
    return ret;
}

/* What server.c calls differs from what the libraries next to it have */
#define scarletbook_open(reader, title) scarletbook_open(reader)
#define sacd_open(device) sacd_open(s_image)
#define bind bind_to_free_port
#define listen listen_and_tell

#include "upstream/src/server.c"

int closesocket(int socket)
{
    return close(socket);
}

int user_requested_exit()
{
    return 0;
}

typedef struct {
    void (*entry)(void *);
    void *arg;
} thread_start_t;

static void *start_thread(void *opaque)
{
    const thread_start_t start = *(thread_start_t *)opaque;

    free(opaque);
    start.entry(start.arg);
    return NULL;
}

int sysThreadCreate(sys_ppu_thread_t *id, void (*entry)(void *), void *arg, int priority,
                    uint64_t stack_size, uint64_t flags, const char *name)
{
    thread_start_t *start = malloc(sizeof(*start));

    if (!start) {
        return -1;
    }
    start->entry = entry;
    start->arg = arg;
    if (pthread_create(id, NULL, start_thread, start) != 0) {
        free(start);
        return -1;
    }
    return pthread_detach(*id);
}

int main(int argc, char **argv)
{
    if (argc != 2) {
        fprintf(stderr, "Usage: %s <image>\n", argv[0]);
        return 1;
    }
    s_image = argv[1];
    init_logging(0);
    listener_thread(NULL);
    return 0;
}
