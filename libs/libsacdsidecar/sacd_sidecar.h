/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Reader for the tag edits in the XML file next to a disc image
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

#ifndef LIBSACDSIDECAR_SACD_SIDECAR_H
#define LIBSACDSIDECAR_SACD_SIDECAR_H

#include <stddef.h>
#include <stdint.h>

typedef enum {
    SACD_SIDECAR_STEREO,
    SACD_SIDECAR_MULTICHANNEL,
    SACD_SIDECAR_AREA_COUNT
} sacd_sidecar_area_t;

typedef enum {
    SACD_SIDECAR_OK,
    SACD_SIDECAR_ERROR_IO,
    SACD_SIDECAR_ERROR_FORMAT,      /**< A part of the file can't be understood */
    SACD_SIDECAR_ERROR_MEMORY
} sacd_sidecar_result_t;

/** Name of an area in the file */
extern const char *const sacd_sidecar_area_types[SACD_SIDECAR_AREA_COUNT];

/**
 * Receives the edit of one track.
 *
 * @param track Number in the file, at least 1
 * @param tag   ID3v2 tag, to be freed with sa_free(); NULL if the tag was removed
 * @return SACD_SIDECAR_ERROR_FORMAT for an edit that doesn't fit the disc
 */
typedef sacd_sidecar_result_t (*sacd_sidecar_edit_fn)(void *opaque, sacd_sidecar_area_t area,
                                                      int track, uint8_t *tag, size_t size);

/** Path of the sidecar file of an image. Free with sa_free(); NULL if memory runs out. */
char *sacd_sidecar_path(const char *iso_path);

/**
 * Report all edits in a sidecar file. The file is only read.
 *
 * @return SACD_SIDECAR_OK, also if there is no file. After SACD_SIDECAR_ERROR_FORMAT the edits
 *         that can be understood have been reported.
 */
sacd_sidecar_result_t sacd_sidecar_read(const char *path, sacd_sidecar_edit_fn edit,
                                        void *opaque);

#endif /* LIBSACDSIDECAR_SACD_SIDECAR_H */
