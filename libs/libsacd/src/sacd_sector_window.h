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

#ifndef LIBSACD_SACD_SECTOR_WINDOW_H
#define LIBSACD_SACD_SECTOR_WINDOW_H

#include <stdbool.h>
#include <stdint.h>

#include "sacd_input.h"

typedef struct {
    sacd_input_t *input;
    uint8_t *buffer;
    uint32_t first_lsn;
    uint32_t sector_count;
    uint32_t last_lsn;
    bool encrypted;
    int error;          /* Of the last read from the input */
} sacd_sector_window_t;

/**
 * @param last_lsn   Last sector to read; the end of the disc if that comes earlier
 * @param encrypted  The sectors need sacd_input_decrypt()
 * @return false if there is no memory
 */
bool sacd_sector_window_init(sacd_sector_window_t *window, sacd_input_t *input, uint32_t last_lsn,
                             bool encrypted);

void sacd_sector_window_free(sacd_sector_window_t *window);

/**
 * @brief Get the SACD_LSN_SIZE bytes of a sector.
 *
 * @return Valid until the next call, or NULL if the sector cannot be read
 */
const uint8_t *sacd_sector_window_get(sacd_sector_window_t *window, uint32_t lsn);

/** @brief Whether the last read failed because of the source, and not because of a damaged spot */
bool sacd_sector_window_is_lost(const sacd_sector_window_t *window);

#endif /* LIBSACD_SACD_SECTOR_WINDOW_H */
