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
 * @file sacd_internal.h
 * @brief What other parts of the library need from an open disc
 */

#ifndef LIBSACD_SACD_INTERNAL_H
#define LIBSACD_SACD_INTERNAL_H

#include <libsacd/sacd.h>

/**
 * @brief Find a copy of the TOC of an area, also if it is damaged.
 *
 * @param copy_nr  0 or 1
 * @return Number of sectors, or 0 if the disc does not have it
 */
uint32_t sacd_find_area_toc(const sacd_t *ctx, channel_t area_type, unsigned int copy_nr,
                            uint32_t *first_sector);

#endif /* LIBSACD_SACD_INTERNAL_H */
