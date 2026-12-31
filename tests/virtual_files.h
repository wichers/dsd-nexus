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
 * @file virtual_files.h
 * @brief Reads the virtual files that libsacdvfs makes of a disc
 */

#ifndef TESTS_VIRTUAL_FILES_H
#define TESTS_VIRTUAL_FILES_H

#include <libsacdvfs/sacd_vfs.h>

typedef struct {
    int count;
    char names[255][SACD_VFS_MAX_FILENAME];
} names_t;

/** Callback for sacd_vfs_readdir(); userdata is a names_t */
int collect_names(const sacd_vfs_entry_t *entry, void *userdata);

/** Copy the DSF file of a track; area is the name of its folder. Fails the test on an error. */
void copy_virtual_track(sacd_vfs_ctx_t *vfs, const char *area, int number, const char *path);

#endif /* TESTS_VIRTUAL_FILES_H */
