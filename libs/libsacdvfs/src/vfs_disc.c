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

#include "vfs_disc.h"

#include "sacd_id3.h"

#include <libsacd/sacd.h>
#include <libsautil/log.h>
#include <libsautil/mem.h>
#include <libsautil/sastring.h>

#include <stdio.h>
#include <string.h>

#define TEXT_CHANNEL 1

static const char *get_album_title(sacd_t *reader)
{
    const char *title = NULL;

    if (sacd_get_album_text(reader, TEXT_CHANNEL, ALBUM_TEXT_TYPE_TITLE, &title) == SACD_OK &&
        title && title[0]) {
        return title;
    }
    if (sacd_get_disc_text(reader, TEXT_CHANNEL, ALBUM_TEXT_TYPE_TITLE, &title) == SACD_OK &&
        title && title[0]) {
        return title;
    }
    return "Unknown Album";
}

static char *make_track_name(sacd_t *reader, uint8_t number)
{
    static const char extension[] = ".dsf";
    char name[SACD_VFS_MAX_FILENAME];
    const char *title = NULL;
    int prefix = snprintf(name, sizeof(name), "%02d. ", number);
    /* A long title is cut, the extension is not */
    const size_t title_size = sizeof(name) - (size_t)prefix - (sizeof(extension) - 1);

    if (sacd_get_track_text(reader, number, TEXT_CHANNEL, TRACK_TYPE_TITLE, &title) == SACD_OK &&
        title && title[0]) {
        sa_utf8_strlcpy(name + prefix, title, title_size);
        sa_sanitize_filename(name + prefix, title_size);
    } else {
        snprintf(name + prefix, title_size, "Track %02d", number);
    }
    return sa_asprintf("%s%s", name, extension);
}

static int load_track(sacd_t *reader, uint8_t number, vfs_track_t *track)
{
    if (sacd_get_track_index_start(reader, number, 1, &track->first_frame) != SACD_OK ||
        sacd_get_track_frame_length(reader, number, &track->frame_count) != SACD_OK) {
        return SACD_VFS_ERROR_FORMAT;
    }
    track->name = make_track_name(reader, number);
    track->disc_tag.data = sacd_id3_tag_render(reader, number, &track->disc_tag.size);
    return track->name && track->disc_tag.data ? SACD_VFS_OK : SACD_VFS_ERROR_MEMORY;
}

static int load_area(sacd_t *reader, vfs_area_info_t *area)
{
    frame_format_t format;
    uint8_t count;

    if (sacd_get_track_count(reader, &count) != SACD_OK ||
        sacd_get_area_channel_count(reader, &area->channel_count) != SACD_OK ||
        sacd_get_area_sample_frequency(reader, &area->sample_rate) != SACD_OK ||
        sacd_get_area_frame_format_enum(reader, &format) != SACD_OK) {
        return SACD_VFS_ERROR_FORMAT;
    }
    if (area->channel_count < 1 || area->channel_count > MAX_CHANNEL_COUNT) {
        return SACD_VFS_ERROR_FORMAT;
    }
    if (count == 0) {
        return SACD_VFS_OK;
    }
    area->frame_format = (sacd_vfs_frame_format_t)format;
    area->tracks = (vfs_track_t *)sa_calloc(count, sizeof(*area->tracks));
    if (!area->tracks) {
        return SACD_VFS_ERROR_MEMORY;
    }
    area->track_count = count;
    for (int i = 0; i < count; i++) {
        const int result = load_track(reader, (uint8_t)(i + 1), &area->tracks[i]);
        if (result != SACD_VFS_OK) {
            return result;
        }
    }
    return SACD_VFS_OK;
}

static int load_disc(sacd_t *reader, vfs_disc_t *disc)
{
    static const channel_t channel_types[VFS_AREA_COUNT] = {
        [SACD_VFS_AREA_STEREO] = TWO_CHANNEL,
        [SACD_VFS_AREA_MULTICHANNEL] = MULTI_CHANNEL,
    };
    char name[SACD_VFS_MAX_FILENAME];

    sa_utf8_strlcpy(name, get_album_title(reader), sizeof(name));
    sa_sanitize_filename(name, sizeof(name));
    disc->album_name = sa_strdup(name);
    if (!disc->album_name) {
        return SACD_VFS_ERROR_MEMORY;
    }
    for (int i = 0; i < VFS_AREA_COUNT; i++) {
        if (sacd_select_channel_type(reader, channel_types[i]) == SACD_OK) {
            const int result = load_area(reader, &disc->areas[i]);
            if (result != SACD_VFS_OK) {
                return result;
            }
        }
    }
    return SACD_VFS_OK;
}

int vfs_error_from_sacd(int error)
{
    switch (error) {
    case SACD_OK: return SACD_VFS_OK;
    case SACD_IO_ERROR: return SACD_VFS_ERROR_IO;
    case SACD_MEMORY_ALLOCATION_ERROR: return SACD_VFS_ERROR_MEMORY;
    default: return SACD_VFS_ERROR_FORMAT;
    }
}

int vfs_disc_load(const char *iso_path, vfs_disc_t **disc)
{
    sacd_t *reader = sacd_create();
    vfs_disc_t *loaded = (vfs_disc_t *)sa_calloc(1, sizeof(*loaded));
    int result = SACD_VFS_ERROR_MEMORY;

    *disc = NULL;
    if (reader && loaded) {
        result = vfs_error_from_sacd(sacd_init(reader, iso_path, 1, 1));
        if (result == SACD_VFS_OK) {
            result = load_disc(reader, loaded);
        }
    }
    sacd_destroy(reader);
    if (result != SACD_VFS_OK) {
        vfs_disc_free(loaded);
        return result;
    }
    *disc = loaded;
    return SACD_VFS_OK;
}

void vfs_disc_free(vfs_disc_t *disc)
{
    if (!disc) {
        return;
    }
    for (int i = 0; i < VFS_AREA_COUNT; i++) {
        for (int t = 0; t < disc->areas[i].track_count; t++) {
            vfs_track_t *track = &disc->areas[i].tracks[t];

            vfs_track_clear_edit(track);
            sa_free(track->name);
            sa_free(track->disc_tag.data);
        }
        sa_free(disc->areas[i].tracks);
    }
    sa_free(disc->album_name);
    sa_free(disc);
}

/* =============================================================================
 * Edits
 * ===========================================================================*/

void vfs_track_set_edit(vfs_track_t *track, vfs_tag_t tag)
{
    sa_free(track->edited_tag.data);
    track->edited_tag = tag;
    track->edited = true;
}

void vfs_track_clear_edit(vfs_track_t *track)
{
    sa_free(track->edited_tag.data);
    memset(&track->edited_tag, 0, sizeof(track->edited_tag));
    track->edited = false;
}

/** Return the next track of the disc, or NULL. Start with an index of 0. */
static vfs_track_t *next_track(const vfs_disc_t *disc, int *index)
{
    int t = (*index)++;

    for (int i = 0; i < VFS_AREA_COUNT; i++) {
        if (t < disc->areas[i].track_count) {
            return &disc->areas[i].tracks[t];
        }
        t -= disc->areas[i].track_count;
    }
    return NULL;
}

bool vfs_disc_has_edits(const vfs_disc_t *disc)
{
    const vfs_track_t *track;

    for (int i = 0; (track = next_track(disc, &i)) != NULL;) {
        if (track->edited) {
            return true;
        }
    }
    return false;
}

void vfs_disc_clear_saved_edits(vfs_disc_t *disc)
{
    vfs_track_t *track;

    for (int i = 0; (track = next_track(disc, &i)) != NULL;) {
        if (!track->unsaved) {
            vfs_track_clear_edit(track);
        }
    }
}

bool vfs_disc_has_unsaved_edits(const vfs_disc_t *disc)
{
    const vfs_track_t *track;

    for (int i = 0; (track = next_track(disc, &i)) != NULL;) {
        if (track->unsaved) {
            return true;
        }
    }
    return false;
}

void vfs_disc_mark_saved(vfs_disc_t *disc)
{
    vfs_track_t *track;

    for (int i = 0; (track = next_track(disc, &i)) != NULL;) {
        track->unsaved = false;
    }
}

void vfs_disc_mark_unsaved(vfs_disc_t *disc)
{
    vfs_track_t *track;

    for (int i = 0; (track = next_track(disc, &i)) != NULL;) {
        track->unsaved |= track->edited;
    }
}

bool vfs_disc_move_unsaved_edits(vfs_disc_t *from, vfs_disc_t *to)
{
    bool complete = true;

    for (int i = 0; i < VFS_AREA_COUNT; i++) {
        for (int t = 0; t < from->areas[i].track_count; t++) {
            vfs_track_t *old = &from->areas[i].tracks[t];
            vfs_track_t *track = t < to->areas[i].track_count ? &to->areas[i].tracks[t] : NULL;

            if (!old->unsaved) {
                continue;
            }
            /* A track that moved belongs to another disc */
            if (!track || track->first_frame != old->first_frame ||
                track->frame_count != old->frame_count) {
                complete = false;
                continue;
            }
            vfs_track_clear_edit(track);
            track->edited_tag = old->edited_tag;
            track->edited = old->edited;
            track->unsaved = true;
            memset(&old->edited_tag, 0, sizeof(old->edited_tag));
            old->edited = false;
            old->unsaved = false;
        }
    }
    return complete;
}
