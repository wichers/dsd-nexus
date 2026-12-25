/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Disc image files, with or without headers and trailers around the sectors.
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
#include "sacd_specification.h"

#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include <libsautil/compat.h>
#include <libsautil/log.h>
#include <libsautil/mem.h>

typedef struct {
    uint32_t header_size;
    uint32_t trailer_size;
} sector_layout_t;

/* The plain layout is last, and stays selected if no signature is found */
static const sector_layout_t sector_layouts[] = {
    {12, 4},
    {6, 0},
    {0, 0},
};
#define SECTOR_LAYOUT_COUNT (sizeof(sector_layouts) / sizeof(sector_layouts[0]))
#define MAX_SECTOR_GAP 16

typedef struct {
    sacd_input_t base;
    FILE *fp;
    sector_layout_t layout;
    uint32_t total_sectors;
} sacd_input_file_t;

static uint32_t stored_sector_size(const sector_layout_t *layout)
{
    return layout->header_size + SACD_LSN_SIZE + layout->trailer_size;
}

static void file_close(sacd_input_t *input)
{
    sacd_input_file_t *self = (sacd_input_file_t *)input;

    fclose(self->fp);
    sa_free(self);
}

static uint32_t file_total_sectors(sacd_input_t *input)
{
    return ((sacd_input_file_t *)input)->total_sectors;
}

static int file_read_sectors(sacd_input_t *input, uint32_t sector_pos, uint32_t sector_count,
                             uint8_t *buffer, uint32_t *sectors_read)
{
    sacd_input_file_t *self = (sacd_input_file_t *)input;
    const uint32_t gap = self->layout.header_size + self->layout.trailer_size;
    uint8_t skipped[MAX_SECTOR_GAP];
    int64_t offset = (int64_t)sector_pos * stored_sector_size(&self->layout) +
                     self->layout.header_size;
    uint32_t i;

    if (sector_pos >= self->total_sectors) {
        return SACD_INPUT_ERR_READ_FAILED;
    }
    if (sector_count > self->total_sectors - sector_pos) {
        sector_count = self->total_sectors - sector_pos;
    }

    if (sa_fseek64(self->fp, offset, SEEK_SET) != 0) {
        return SACD_INPUT_ERR_READ_FAILED;
    }

    if (gap == 0) {
        *sectors_read = (uint32_t)fread(buffer, SACD_LSN_SIZE, sector_count, self->fp);
    } else {
        for (i = 0; i < sector_count; i++) {
            if (i > 0 && fread(skipped, gap, 1, self->fp) != 1) {
                break;
            }
            if (fread(buffer + (size_t)i * SACD_LSN_SIZE, SACD_LSN_SIZE, 1, self->fp) != 1) {
                break;
            }
        }
        *sectors_read = i;
    }

    return *sectors_read == sector_count ? SACD_INPUT_OK : SACD_INPUT_ERR_READ_FAILED;
}

static const sacd_input_ops_t file_input_ops = {
    .close = file_close,
    .read_sectors = file_read_sectors,
    .total_sectors = file_total_sectors,
};

static bool has_master_toc(FILE *fp, const sector_layout_t *layout)
{
    const int64_t offset = (int64_t)MASTER_TOC1_START * stored_sector_size(layout) +
                           layout->header_size;
    uint64_t signature;

    return sa_fseek64(fp, offset, SEEK_SET) == 0 &&
           fread(&signature, sizeof(signature), 1, fp) == 1 && signature == MASTER_TOC_SIGN;
}

int sacd_input_open_file(const char *path, sacd_input_t **out)
{
    sacd_input_file_t *self;
    int64_t size;
    uint64_t sectors;

    if (!path || !out) {
        return SACD_INPUT_ERR_INVALID_ARG;
    }
    *out = NULL;

    self = (sacd_input_file_t *)sa_calloc(1, sizeof(*self));
    if (!self) {
        return SACD_INPUT_ERR_OUT_OF_MEMORY;
    }
    self->base.ops = &file_input_ops;

    self->fp = sa_fopen(path, "rb");
    if (!self->fp) {
        sa_log(NULL, SA_LOG_ERROR, "%s: cannot open: %s\n", path, strerror(errno));
        sa_free(self);
        return SACD_INPUT_ERR_OPEN_FAILED;
    }

    if (sa_fseek64(self->fp, 0, SEEK_END) != 0 || (size = sa_ftell64(self->fp)) < 0) {
        sa_log(NULL, SA_LOG_ERROR, "%s: cannot get the size: %s\n", path, strerror(errno));
        file_close(&self->base);
        return SACD_INPUT_ERR_OPEN_FAILED;
    }

    for (size_t i = 0; i < SECTOR_LAYOUT_COUNT; i++) {
        self->layout = sector_layouts[i];
        if (has_master_toc(self->fp, &self->layout)) {
            break;
        }
    }

    /* The file may end right behind the data of its last sector */
    sectors = ((uint64_t)size + self->layout.trailer_size) / stored_sector_size(&self->layout);
    self->total_sectors = sectors > UINT32_MAX ? UINT32_MAX : (uint32_t)sectors;

    *out = &self->base;
    return SACD_INPUT_OK;
}
