/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Everything the VFS shows of one disc, read once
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

#ifndef LIBSACDVFS_VFS_DISC_H
#define LIBSACDVFS_VFS_DISC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <libsacdvfs/sacd_vfs.h>

#define VFS_AREA_COUNT 2

typedef struct {
    uint8_t *data;
    size_t size;
} vfs_tag_t;

typedef struct {
    char *name;             /* File name, "NN. Title.dsf" */
    uint32_t first_frame;
    uint32_t frame_count;
    vfs_tag_t disc_tag;     /* Tag made from the texts on the disc */
    vfs_tag_t edited_tag;   /* Replaces disc_tag if edited is set; may be empty */
    bool edited;
    bool unsaved;           /* The edit, or its removal, is not in the sidecar yet */
} vfs_track_t;

typedef struct {
    uint8_t track_count;    /* 0 if the disc lacks this area */
    uint16_t channel_count;
    uint32_t sample_rate;
    sacd_vfs_frame_format_t frame_format;
    vfs_track_t *tracks;
} vfs_area_info_t;

typedef struct {
    char *album_name;
    vfs_area_info_t areas[VFS_AREA_COUNT];  /* By sacd_vfs_area_t */
} vfs_disc_t;

/**
 * Read the contents of a disc image.
 *
 * @return SACD_VFS_OK, SACD_VFS_ERROR_FORMAT if this is no usable disc,
 *         or another error if it could not be read
 */
int vfs_disc_load(const char *iso_path, vfs_disc_t **disc);

/** Translate a result of libsacd about an image. */
int vfs_error_from_sacd(int error);
void vfs_disc_free(vfs_disc_t *disc);

static inline const vfs_tag_t *vfs_track_tag(const vfs_track_t *track)
{
    return track->edited ? &track->edited_tag : &track->disc_tag;
}

/** Replace the edit of a track. Takes over the data of the tag. */
void vfs_track_set_edit(vfs_track_t *track, vfs_tag_t tag);
void vfs_track_clear_edit(vfs_track_t *track);

bool vfs_disc_has_edits(const vfs_disc_t *disc);

/** Forget the edits that came from the sidecar. */
void vfs_disc_clear_saved_edits(vfs_disc_t *disc);
bool vfs_disc_has_unsaved_edits(const vfs_disc_t *disc);

/** Note whether the sidecar has the edits of all tracks, or none of them. */
void vfs_disc_mark_saved(vfs_disc_t *disc);
void vfs_disc_mark_unsaved(vfs_disc_t *disc);

/**
 * Move the unsaved edits to another reading of the disc.
 *
 * @return false if the other disc lacks one of the tracks; its edit stays behind
 */
bool vfs_disc_move_unsaved_edits(vfs_disc_t *from, vfs_disc_t *to);

#endif /* LIBSACDVFS_VFS_DISC_H */
