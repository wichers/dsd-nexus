/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Source selection and dispatch to the backends.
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

#include <ctype.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include <libsautil/log.h>
#include <libsautil/sa_path.h>

#define MAX_HOST_SIZE 256

/* Splits "host:port". A name without a dot is a host too, a single letter is a drive. */
static bool parse_network_path(const char *path, char *host, size_t host_size, uint16_t *port)
{
    const char *colon = strrchr(path, ':');
    const char *p;
    unsigned long value = 0;
    size_t length;

    if (!colon || strpbrk(path, "/\\")) {
        return false;
    }

    length = (size_t)(colon - path);
    if (length < 2 || length >= host_size || colon[1] == '\0') {
        return false;
    }

    for (p = colon + 1; *p; p++) {
        if (!isdigit((unsigned char)*p)) {
            return false;
        }
        value = value * 10 + (unsigned long)(*p - '0');
        if (value > UINT16_MAX) {
            return false;
        }
    }
    if (value == 0) {
        return false;
    }

    memcpy(host, path, length);
    host[length] = '\0';
    *port = (uint16_t)value;
    return true;
}

static bool is_device_path(const char *path)
{
#ifdef _WIN32
    if (isalpha((unsigned char)path[0]) && path[1] == ':' &&
        (path[2] == '\0' || (sa_is_path_separator(path[2]) && path[3] == '\0'))) {
        return true;
    }
    return strncmp(path, "\\\\.\\", 4) == 0 || strncmp(path, "//./", 4) == 0;
#else
    return strncmp(path, "/dev/", 5) == 0;
#endif
}

sacd_source_type_t sacd_get_source_type(const char *path)
{
    char host[MAX_HOST_SIZE];
    uint16_t port;

    if (path && is_device_path(path)) {
        return SACD_SOURCE_DRIVE;
    }
    if (path && parse_network_path(path, host, sizeof(host), &port)) {
        return SACD_SOURCE_NETWORK;
    }
    return SACD_SOURCE_FILE;
}

int sacd_input_open(const char *path, sacd_input_t **out)
{
    char host[MAX_HOST_SIZE];
    uint16_t port;

    if (!path || !out) {
        return SACD_INPUT_ERR_INVALID_ARG;
    }
    *out = NULL;

    if (is_device_path(path)) {
#ifndef SACD_NO_PS3DRIVE
        sa_log(NULL, SA_LOG_VERBOSE, "sacd: opening the drive %s\n", path);
        return sacd_input_open_device(path, out);
#else
        sa_log(NULL, SA_LOG_ERROR, "%s: built without drive support\n", path);
        return SACD_INPUT_ERR_NOT_SUPPORTED;
#endif
    }

    if (parse_network_path(path, host, sizeof(host), &port)) {
#ifndef SACD_NO_PS3DRIVE
        sa_log(NULL, SA_LOG_VERBOSE, "sacd: connecting to the server %s\n", path);
        return sacd_input_open_network(host, port, out);
#else
        sa_log(NULL, SA_LOG_ERROR, "%s: built without network support\n", path);
        return SACD_INPUT_ERR_NOT_SUPPORTED;
#endif
    }

    sa_log(NULL, SA_LOG_VERBOSE, "sacd: opening the image %s\n", path);
    return sacd_input_open_file(path, out);
}

void sacd_input_close(sacd_input_t *input)
{
    if (input) {
        input->ops->close(input);
    }
}

void sacd_input_set_interrupt(sacd_input_t *input, bool (*interrupted)(void *arg), void *arg)
{
    input->interrupted = interrupted;
    input->interrupt_arg = arg;
}

uint32_t sacd_input_total_sectors(sacd_input_t *input)
{
    return input ? input->ops->total_sectors(input) : 0;
}

int sacd_input_authenticate(sacd_input_t *input)
{
    if (!input) {
        return SACD_INPUT_ERR_INVALID_ARG;
    }
    return input->ops->authenticate ? input->ops->authenticate(input) : SACD_INPUT_OK;
}

bool sacd_input_is_encrypted(const sacd_input_t *input)
{
    return input && input->ops->decrypt;
}

int sacd_input_decrypt(sacd_input_t *input, uint8_t *buffer, uint32_t sector_count)
{
    if (!input || !buffer) {
        return SACD_INPUT_ERR_INVALID_ARG;
    }
    return input->ops->decrypt ? input->ops->decrypt(input, buffer, sector_count) : SACD_INPUT_OK;
}

int sacd_input_read_sectors(sacd_input_t *input, uint32_t sector_pos, uint32_t sector_count,
                            uint8_t *buffer, uint32_t *sectors_read)
{
    int ret;

    if (!sectors_read) {
        return SACD_INPUT_ERR_INVALID_ARG;
    }
    *sectors_read = 0;

    if (!input || !buffer) {
        return SACD_INPUT_ERR_INVALID_ARG;
    }
    if (sector_count == 0) {
        return SACD_INPUT_OK;
    }

    ret = input->ops->read_sectors(input, sector_pos, sector_count, buffer, sectors_read);
    if (ret == SACD_INPUT_OK && *sectors_read != sector_count) {
        return SACD_INPUT_ERR_READ_FAILED;
    }
    return ret;
}
