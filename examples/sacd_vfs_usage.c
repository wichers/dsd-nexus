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
 * Reads an SACD image through libsacdvfs, as a player or converter could.
 *
 *   sacd_vfs_usage <image.iso>                      list the tracks
 *   sacd_vfs_usage <image.iso> <path> <file.dsf>    copy the track at a listed path
 *
 * Every track is a complete DSF file: a player that reads DSF can use
 * sacd_vfs_file_pread() in place of reading a file, and seek freely.
 */

#include <libsacdvfs/sacd_vfs.h>

#include <stdio.h>
#include <stdlib.h>

typedef struct {
    sacd_vfs_ctx_t *vfs;
    const char *parent;
} listing_t;

static int list_entry(const sacd_vfs_entry_t *entry, void *userdata)
{
    const listing_t *listing = userdata;
    char path[SACD_VFS_MAX_PATH];
    sacd_vfs_file_t *file;
    sacd_vfs_file_info_t info;

    snprintf(path, sizeof(path), "%s/%s", listing->parent, entry->name);

    if (entry->type == SACD_VFS_ENTRY_DIRECTORY) {
        listing_t children = { listing->vfs, path };
        return sacd_vfs_readdir(listing->vfs, path, list_entry, &children) < 0;
    }

    /* Opening a file is cheap: the image is only read once audio is requested */
    if (sacd_vfs_file_open(listing->vfs, path, &file) != SACD_VFS_OK)
        return 1;
    if (sacd_vfs_file_get_info(file, &info) == SACD_VFS_OK)
        printf("%s\n    %u channels, %u Hz, %.1f s, %s, %llu bytes\n", path,
               info.channel_count, info.sample_rate, info.duration_seconds,
               info.frame_format == SACD_VFS_FRAME_DST ? "DST" : "DSD",
               (unsigned long long)info.total_size);
    sacd_vfs_file_close(file);
    return 0;
}

static int copy_track(sacd_vfs_ctx_t *vfs, const char *path, const char *out_path)
{
    enum { CHUNK = 1024 * 1024 };
    sacd_vfs_file_t *file = NULL;
    uint8_t *buffer = malloc(CHUNK);
    FILE *out = NULL;
    uint64_t offset = 0;
    size_t bytes_read = 0;
    int result = SACD_VFS_ERROR_MEMORY;

    if (buffer)
        result = sacd_vfs_file_open(vfs, path, &file);
    if (result == SACD_VFS_OK && !(out = fopen(out_path, "wb")))
        result = SACD_VFS_ERROR_IO;

    while (result == SACD_VFS_OK) {
        result = sacd_vfs_file_pread(file, buffer, CHUNK, offset, &bytes_read);
        if (result != SACD_VFS_OK || bytes_read == 0)
            break;
        if (fwrite(buffer, 1, bytes_read, out) != bytes_read)
            result = SACD_VFS_ERROR_IO;
        offset += bytes_read;
    }

    if (out && fclose(out) != 0 && result == SACD_VFS_OK)
        result = SACD_VFS_ERROR_IO;
    if (file)
        sacd_vfs_file_close(file);
    free(buffer);
    return result;
}

int main(int argc, char *argv[])
{
    sacd_vfs_ctx_t *vfs;
    int result;

    if (argc != 2 && argc != 4) {
        fprintf(stderr, "Usage: %s <image.iso> [<path> <file.dsf>]\n", argv[0]);
        return EXIT_FAILURE;
    }

    vfs = sacd_vfs_create();
    if (!vfs)
        return EXIT_FAILURE;

    result = sacd_vfs_open(vfs, argv[1]);
    if (result == SACD_VFS_OK && argc == 4) {
        result = copy_track(vfs, argv[2], argv[3]);
    } else if (result == SACD_VFS_OK) {
        listing_t root = { vfs, "" };
        int count = sacd_vfs_readdir(vfs, "/", list_entry, &root);
        result = count < 0 ? count : SACD_VFS_OK;
    }

    if (result != SACD_VFS_OK)
        fprintf(stderr, "%s: %s\n", argv[1], sacd_vfs_error_string(result));

    sacd_vfs_destroy(vfs);
    return result == SACD_VFS_OK ? EXIT_SUCCESS : EXIT_FAILURE;
}
