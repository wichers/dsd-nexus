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

#include "virtual_files.h"

#include "dsdpipe_fixtures.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <setjmp.h>
#include <cmocka.h>

int collect_names(const sacd_vfs_entry_t *entry, void *userdata)
{
    names_t *names = userdata;

    if (names->count == 255) {
        return 1;
    }
    strcpy(names->names[names->count++], entry->name);
    return 0;
}

void copy_virtual_track(sacd_vfs_ctx_t *vfs, const char *area, int number, const char *path)
{
    names_t *names = calloc(1, sizeof(*names));
    char folder[2 * SACD_VFS_MAX_FILENAME];
    char name[3 * SACD_VFS_MAX_FILENAME];
    sacd_vfs_file_t *file = NULL;
    sacd_vfs_file_info_t info;
    size_t size = 0;
    uint8_t *data;

    assert_non_null(names);
    assert_int_equal(sacd_vfs_readdir(vfs, "/", collect_names, names), 1);
    snprintf(folder, sizeof(folder), "/%s/%s", names->names[0], area);
    names->count = 0;
    assert_true(sacd_vfs_readdir(vfs, folder, collect_names, names) >= number);
    snprintf(name, sizeof(name), "%s/%s", folder, names->names[number - 1]);
    free(names);

    assert_int_equal(sacd_vfs_file_open(vfs, name, &file), SACD_VFS_OK);
    assert_int_equal(sacd_vfs_file_get_info(file, &info), SACD_VFS_OK);
    data = malloc((size_t)info.total_size);
    assert_non_null(data);
    assert_int_equal(sacd_vfs_file_pread(file, data, (size_t)info.total_size, 0, &size),
                     SACD_VFS_OK);
    assert_int_equal(size, info.total_size);
    sacd_vfs_file_close(file);
    write_file(path, data, size);
    free(data);
}
