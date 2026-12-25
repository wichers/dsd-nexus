/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Frame reader for plain DSD, with a fixed number of sectors per group of frames.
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

#ifndef LIBSACD_SACD_DSD_READER_H
#define LIBSACD_SACD_DSD_READER_H

#include "sacd_frame_reader.h"

/** @return A reader without its base fields, or NULL if there is no memory */
sacd_frame_reader_t *sacd_dsd_reader_alloc(void);

#endif /* LIBSACD_SACD_DSD_READER_H */
