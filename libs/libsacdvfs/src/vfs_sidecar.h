/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Tag edits, kept in an XML file next to the disc image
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

#ifndef LIBSACDVFS_VFS_SIDECAR_H
#define LIBSACDVFS_VFS_SIDECAR_H

#include "vfs_disc.h"

/**
 * Apply the edits in a sidecar file to the tracks of a disc that have no unsaved edit.
 *
 * @return SACD_VFS_OK, also if there is no file. SACD_VFS_ERROR_FORMAT if a part of it
 *         can't be understood; the edits that can are applied.
 */
int vfs_sidecar_load(const char *path, vfs_disc_t *disc);

/**
 * Write the edits of a disc, or remove the file if there are none. The file is
 * replaced as a whole or, on failure, not touched.
 */
int vfs_sidecar_save(const char *path, const char *iso_name, const vfs_disc_t *disc);

/** Rename a sidecar file that can't be understood, so that saving doesn't destroy it. */
int vfs_sidecar_set_aside(const char *path);

#endif /* LIBSACDVFS_VFS_SIDECAR_H */
