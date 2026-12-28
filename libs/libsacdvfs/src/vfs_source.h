/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Access to the directory tree that holds the disc images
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

#ifndef LIBSACDVFS_VFS_SOURCE_H
#define LIBSACDVFS_VFS_SOURCE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

typedef struct {
    bool is_dir;
    bool is_file;
    uint32_t mode;          /* Unix permission bits */
    uint64_t size;
    uint64_t inode;
    int64_t mtime, atime, ctime;
    uint32_t mtime_ns, ctime_ns;
} vfs_source_info_t;

typedef struct {
    char *name;
    bool is_dir;
} vfs_source_entry_t;

/** Look up a path, following links. Returns 0 or an errno value; info is zeroed on failure. */
int vfs_source_stat(const char *path, vfs_source_info_t *info);

/** As vfs_source_stat(), for an open file, which may have no path any more. */
int vfs_source_stat_open(FILE *file, vfs_source_info_t *info);

/** Whether two lookups of one path found the same, unmodified file (or both found nothing). */
bool vfs_source_unchanged(const vfs_source_info_t *a, const vfs_source_info_t *b);

/**
 * List a directory without "." and "..", sorted by name.
 * Returns 0 or an errno value. Release the list with vfs_source_list_free().
 */
int vfs_source_list(const char *path, vfs_source_entry_t **entries, size_t *count);
void vfs_source_list_free(vfs_source_entry_t *entries, size_t count);

#endif /* LIBSACDVFS_VFS_SOURCE_H */
