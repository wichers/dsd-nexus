/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief PS3 drives attached to this machine.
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

#include <libps3drive/ps3drive.h>

#include <libsautil/log.h>
#include <libsautil/mem.h>

typedef struct {
    sacd_input_t base;
    ps3drive_t *drive;
    uint32_t total_sectors;
} sacd_input_ps3drive_t;

static void ps3drive_input_close(sacd_input_t *input)
{
    sacd_input_ps3drive_t *self = (sacd_input_ps3drive_t *)input;

    ps3drive_close(self->drive);
    sa_free(self);
}

static uint32_t ps3drive_input_total_sectors(sacd_input_t *input)
{
    return ((sacd_input_ps3drive_t *)input)->total_sectors;
}

static int ps3drive_input_read_sectors(sacd_input_t *input, uint32_t sector_pos,
                                       uint32_t sector_count, uint8_t *buffer,
                                       uint32_t *sectors_read)
{
    sacd_input_ps3drive_t *self = (sacd_input_ps3drive_t *)input;

    *sectors_read = ps3drive_read_sectors(self->drive, sector_pos, sector_count, buffer);
    return *sectors_read == sector_count ? SACD_INPUT_OK : SACD_INPUT_ERR_READ_FAILED;
}

static int ps3drive_input_authenticate(sacd_input_t *input)
{
    sacd_input_ps3drive_t *self = (sacd_input_ps3drive_t *)input;

    if (ps3drive_authenticate(self->drive) != PS3DRIVE_OK ||
        ps3drive_sac_key_exchange(self->drive, NULL, NULL) != PS3DRIVE_OK) {
        sa_log(NULL, SA_LOG_ERROR, "drive: authentication failed: %s\n",
               ps3drive_get_error(self->drive));
        return SACD_INPUT_ERR_AUTH_FAILED;
    }

    /* Authentication switches a hybrid disc to its SACD layer */
    if (ps3drive_get_total_sectors(self->drive, &self->total_sectors) != PS3DRIVE_OK) {
        sa_log(NULL, SA_LOG_ERROR, "drive: cannot get the disc size: %s\n",
               ps3drive_get_error(self->drive));
        return SACD_INPUT_ERR_READ_FAILED;
    }
    return SACD_INPUT_OK;
}

static int ps3drive_input_decrypt(sacd_input_t *input, uint8_t *buffer, uint32_t sector_count)
{
    sacd_input_ps3drive_t *self = (sacd_input_ps3drive_t *)input;

    return ps3drive_decrypt(self->drive, buffer, sector_count) == PS3DRIVE_OK
               ? SACD_INPUT_OK
               : SACD_INPUT_ERR_READ_FAILED;
}

static const sacd_input_ops_t ps3drive_input_ops = {
    .close = ps3drive_input_close,
    .read_sectors = ps3drive_input_read_sectors,
    .total_sectors = ps3drive_input_total_sectors,
    .authenticate = ps3drive_input_authenticate,
    .decrypt = ps3drive_input_decrypt,
};

int sacd_input_open_device(const char *device, sacd_input_t **out)
{
    sacd_input_ps3drive_t *self;
    ps3drive_error_t ret;

    if (!device || !out) {
        return SACD_INPUT_ERR_INVALID_ARG;
    }
    *out = NULL;

    self = (sacd_input_ps3drive_t *)sa_calloc(1, sizeof(*self));
    if (!self) {
        return SACD_INPUT_ERR_OUT_OF_MEMORY;
    }
    self->base.ops = &ps3drive_input_ops;

    ret = ps3drive_open(device, &self->drive);
    if (ret != PS3DRIVE_OK) {
        sa_log(NULL, SA_LOG_ERROR, "drive: cannot open %s: %s\n", device,
               ps3drive_error_string(ret));
        sa_free(self);
        return SACD_INPUT_ERR_OPEN_FAILED;
    }

    *out = &self->base;
    return SACD_INPUT_OK;
}
