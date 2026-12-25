/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Choosing an image without reading it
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

#include "sacd_id3.h"

#ifndef LIBSACDVFS_VFS_IMAGE_H
#define LIBSACDVFS_VFS_IMAGE_H

#include <libsacdvfs/sacd_vfs.h>

/** Set the image of a context. The first sacd_vfs_refresh() reads it. */
int vfs_set_image(sacd_vfs_ctx_t *ctx, const char *iso_path);

#endif /* LIBSACDVFS_VFS_IMAGE_H */
