/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Read-ahead buffer over the sectors of one track area.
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

#include "sacd_sector_window.h"

#include <libsautil/mem.h>

#define WINDOW_SECTORS 64

bool sacd_sector_window_init(sacd_sector_window_t *window, sacd_input_t *input, uint32_t last_lsn,
                             bool encrypted)
{
    const uint32_t total_sectors = sacd_input_total_sectors(input);

    window->input = input;
    window->first_lsn = 0;
    window->sector_count = 0;
    window->last_lsn = last_lsn;
    window->encrypted = encrypted;
    window->error = SACD_INPUT_OK;
    if (total_sectors > 0 && last_lsn >= total_sectors) {
        window->last_lsn = total_sectors - 1;
    }

    window->buffer = (uint8_t *)sa_malloc((size_t)WINDOW_SECTORS * SACD_LSN_SIZE);
    return window->buffer != NULL;
}

void sacd_sector_window_free(sacd_sector_window_t *window)
{
    sa_free(window->buffer);
    window->buffer = NULL;
    window->sector_count = 0;
}

/* Trying again would only cost time */
static bool is_gone(const sacd_sector_window_t *window)
{
    return window->error == SACD_INPUT_ERR_LOST || window->error == SACD_INPUT_ERR_NETWORK;
}

bool sacd_sector_window_is_lost(const sacd_sector_window_t *window)
{
    return is_gone(window) || window->error == SACD_INPUT_ERR_INTERRUPTED;
}

static bool window_load(sacd_sector_window_t *window, uint32_t lsn, uint32_t count)
{
    uint32_t sectors_read = 0;

    if (is_gone(window)) {
        return false;
    }

    /* A failed read can still have delivered the first sectors */
    window->error = sacd_input_read_sectors(window->input, lsn, count, window->buffer,
                                            &sectors_read);
    if (sectors_read > 0 && window->encrypted &&
        sacd_input_decrypt(window->input, window->buffer, sectors_read) != SACD_INPUT_OK) {
        sectors_read = 0;
    }

    window->first_lsn = lsn;
    window->sector_count = sectors_read;
    return sectors_read > 0;
}

const uint8_t *sacd_sector_window_get(sacd_sector_window_t *window, uint32_t lsn)
{
    if (lsn < window->first_lsn || lsn - window->first_lsn >= window->sector_count) {
        uint32_t count = WINDOW_SECTORS;

        if (lsn > window->last_lsn) {
            return NULL;
        }
        if (count - 1 > window->last_lsn - lsn) {
            count = window->last_lsn - lsn + 1;
        }
        /* Some drives fail a whole request because of one bad sector in it */
        if (!window_load(window, lsn, count) && (count == 1 || !window_load(window, lsn, 1))) {
            return NULL;
        }
    }

    return window->buffer + (size_t)(lsn - window->first_lsn) * SACD_LSN_SIZE;
}
