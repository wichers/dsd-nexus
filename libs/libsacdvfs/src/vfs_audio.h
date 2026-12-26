/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Decoded audio of one track, by frame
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

#ifndef LIBSACDVFS_VFS_AUDIO_H
#define LIBSACDVFS_VFS_AUDIO_H

#include <stdint.h>

#include <libsacdvfs/sacd_vfs.h>

typedef struct vfs_audio vfs_audio_t;

typedef struct {
    const char *iso_path;
    sacd_vfs_area_t area;
    uint8_t track_number;
    uint32_t first_frame;
    uint32_t frame_count;
    uint32_t channels;
    sacd_vfs_frame_format_t frame_format;
} vfs_audio_source_t;

/**
 * Open the audio of a track. Not thread-safe: calls on one handle must not overlap.
 *
 * @param source  The track; iso_path must stay valid until the handle is closed
 * @param pool    Decodes DST frames; NULL to use one thread
 */
int vfs_audio_open(const vfs_audio_source_t *source, sa_tpool *pool, vfs_audio_t **audio);
void vfs_audio_close(vfs_audio_t *audio);

/**
 * Get one frame of plain DSD with interleaved channels, valid until the next call.
 * A frame that can't be read or decoded is returned as silence.
 *
 * Going back to the frame before the last one is free: it is not decoded again.
 *
 * @param frame  Frame in the track, below its frame_count
 * @return NULL if there is no memory for it
 */
const uint8_t *vfs_audio_get_frame(vfs_audio_t *audio, uint32_t frame);

#endif /* LIBSACDVFS_VFS_AUDIO_H */
