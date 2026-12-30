/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Cover art from an image file next to the source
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

#include "dsdpipe_internal.h"

#include <libsautil/compat.h>
#include <libsautil/log.h>
#include <libsautil/mem.h>
#include <libsautil/sa_path.h>
#include <libsautil/sastring.h>

#include <stdio.h>
#include <string.h>

/**
 * @brief Read an image file whose size and type can be used
 */
static int read_image(const char *path, dsdpipe_metadata_t *metadata)
{
    FILE *file = sa_fopen(path, "rb");
    int64_t size = -1;
    uint8_t *data = NULL;
    int result = DSDPIPE_OK;

    if (file && sa_fseek64(file, 0, SEEK_END) == 0) {
        size = sa_ftell64(file);
    }
    if (size > (int64_t)DSDPIPE_MAX_PICTURE_SIZE) {
        sa_log(NULL, SA_LOG_WARNING, "The cover is too large and is left out: %s\n", path);
    } else if (size > 0 && sa_fseek64(file, 0, SEEK_SET) == 0) {
        data = (uint8_t *)sa_malloc((size_t)size);
        if (!data) {
            result = DSDPIPE_ERROR_OUT_OF_MEMORY;
        }
    }

    const bool complete = data && fread(data, 1, (size_t)size, file) == (size_t)size;
    const char *mime_type = complete ? dsdpipe_picture_type(data, (size_t)size) : NULL;
    if (mime_type) {
        result = dsdpipe_metadata_set_picture(metadata, mime_type, data, (size_t)size);
    } else if (result == DSDPIPE_OK && size <= (int64_t)DSDPIPE_MAX_PICTURE_SIZE) {
        sa_log(NULL, SA_LOG_WARNING, "The cover is not a readable JPEG or PNG image: %s\n", path);
    }

    sa_free(data);
    if (file) {
        fclose(file);
    }
    return result;
}

int dsdpipe_cover_file_read(const char *source_path, dsdpipe_metadata_t *metadata)
{
    /* A drive or a network player has no folder */
    if (!sa_file_exists(source_path)) {
        return DSDPIPE_OK;
    }

    const char *file_name = sa_basename(source_path);
    const char *extension = strrchr(file_name, '.');
    const int folder_length = (int)(file_name - source_path);
    const struct {
        const char *text;
        size_t length;
    } names[] = {
        {file_name, extension ? (size_t)(extension - file_name) : strlen(file_name)},
        {"cover", 5}, {"Cover", 5}, {"folder", 6}, {"Folder", 6},
    };
    static const char *const extensions[] = {"jpg", "jpeg", "png"};

    for (size_t n = 0; n < sizeof(names) / sizeof(names[0]); n++) {
        for (size_t e = 0; e < sizeof(extensions) / sizeof(extensions[0]); e++) {
            int result = DSDPIPE_OK;
            char *path = sa_asprintf("%.*s%.*s.%s", folder_length, source_path,
                                     (int)names[n].length, names[n].text, extensions[e]);
            if (!path) {
                return DSDPIPE_ERROR_OUT_OF_MEMORY;
            }
            if (sa_file_exists(path)) {
                result = read_image(path, metadata);
            }
            sa_free(path);
            if (result != DSDPIPE_OK || metadata->picture.data) {
                return result;
            }
        }
    }
    return DSDPIPE_OK;
}
