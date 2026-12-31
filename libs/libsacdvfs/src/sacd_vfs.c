/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Contents of one SACD image as DSF files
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

#include <libsacdvfs/sacd_vfs.h>

#include "dsf_layout.h"
#include "vfs_audio.h"
#include "vfs_disc.h"
#include "vfs_image.h"
#include "vfs_sidecar.h"
#include "vfs_source.h"

#include <sacd_sidecar.h>

#include <libsacd/sacd.h>
#include <libsautil/log.h>
#include <libsautil/macros.h>
#include <libsautil/mem.h>
#include <libsautil/sa_threads.h>
#include <libsautil/sastring.h>

#include <stdio.h>
#include <string.h>

/** An ID3v2 tag can't be larger, because its header has 28 bits for the size */
#define MAX_TAG_SIZE ((size_t)1 << 28)

/** A shorter file has no room for the master TOC, sectors 510 to 519 of every SACD */
#define MIN_IMAGE_SIZE ((uint64_t)520 * 2048)

static const char *const area_names[VFS_AREA_COUNT] = {
    [SACD_VFS_AREA_STEREO] = "Stereo",
    [SACD_VFS_AREA_MULTICHANNEL] = "Multi-channel",
};

/*
 * The disc image is only open while its contents are read into the disc table and
 * while a file reads audio. The lock guards everything but iso_path and sidecar_path.
 * A file lock may be held when taking it, never the other way round.
 */
struct sacd_vfs_ctx {
    mtx_t lock;
    char *iso_path;
    char *sidecar_path;
    bool visible[VFS_AREA_COUNT];

    vfs_disc_t *disc;           /* NULL if the image is not usable */
    int load_error;             /* Why disc is NULL */
    vfs_source_info_t iso;      /* The files that disc was made from */
    vfs_source_info_t sidecar;
    int sidecar_error;          /* Result of reading the sidecar */
};

/* The lock guards the tag, the position and the audio. */
struct sacd_vfs_file {
    mtx_t lock;
    sacd_vfs_ctx_t *ctx;
    sa_tpool *pool;
    vfs_source_info_t iso;
    vfs_audio_source_t source;
    dsf_layout_t layout;

    vfs_audio_t *audio;         /* Opened by the first read of audio */
    uint8_t *tag;
    size_t tag_size;
    size_t tag_capacity;
    bool tag_changed;
    uint64_t position;
};

const char *sacd_vfs_error_string(int error)
{
    switch (error) {
    case SACD_VFS_OK: return "Success";
    case SACD_VFS_ERROR_INVALID_PARAMETER: return "Invalid parameter";
    case SACD_VFS_ERROR_NOT_FOUND: return "Not found";
    case SACD_VFS_ERROR_IO: return "I/O error";
    case SACD_VFS_ERROR_MEMORY: return "Out of memory";
    case SACD_VFS_ERROR_NOT_OPEN: return "Not open";
    case SACD_VFS_ERROR_SEEK: return "Invalid seek";
    case SACD_VFS_ERROR_FORMAT: return "Not a usable SACD image";
    case SACD_VFS_ERROR_EOF: return "End of file";
    case SACD_VFS_ERROR_ACCESS: return "Not allowed";
    default: return "Unknown error";
    }
}

/* =============================================================================
 * Context
 * ===========================================================================*/

sacd_vfs_ctx_t *sacd_vfs_create(void)
{
    sacd_vfs_ctx_t *ctx = (sacd_vfs_ctx_t *)sa_calloc(1, sizeof(*ctx));

    if (!ctx) {
        return NULL;
    }
    if (mtx_init(&ctx->lock, mtx_plain) != thrd_success) {
        sa_free(ctx);
        return NULL;
    }
    ctx->load_error = SACD_VFS_ERROR_NOT_OPEN;
    ctx->visible[SACD_VFS_AREA_STEREO] = true;
    ctx->visible[SACD_VFS_AREA_MULTICHANNEL] = true;
    return ctx;
}

void sacd_vfs_destroy(sacd_vfs_ctx_t *ctx)
{
    if (ctx) {
        sacd_vfs_close(ctx);
        mtx_destroy(&ctx->lock);
        sa_free(ctx);
    }
}

int sacd_vfs_close(sacd_vfs_ctx_t *ctx)
{
    if (!ctx) {
        return SACD_VFS_ERROR_INVALID_PARAMETER;
    }
    vfs_disc_free(ctx->disc);
    ctx->disc = NULL;
    ctx->load_error = SACD_VFS_ERROR_NOT_OPEN;
    sa_freep(&ctx->iso_path);
    sa_freep(&ctx->sidecar_path);
    return SACD_VFS_OK;
}

/** Take the edits from the sidecar, except for tracks with an unsaved edit. */
static void load_sidecar(sacd_vfs_ctx_t *ctx)
{
    vfs_disc_clear_saved_edits(ctx->disc);
    ctx->sidecar_error = vfs_sidecar_load(ctx->sidecar_path, ctx->disc);
    if (ctx->sidecar_error != SACD_VFS_OK) {
        sa_log(NULL, SA_LOG_WARNING, "vfs: cannot use all tags in %s: %s\n", ctx->sidecar_path,
               sacd_vfs_error_string(ctx->sidecar_error));
    }
}

/** Bring the disc table up to date with the files. The caller holds the lock. */
static int refresh(sacd_vfs_ctx_t *ctx)
{
    vfs_source_info_t iso, sidecar;
    vfs_disc_t *disc = NULL;
    int result;

    if (!ctx->iso_path) {
        return SACD_VFS_ERROR_NOT_OPEN;
    }
    vfs_source_stat(ctx->iso_path, &iso);
    vfs_source_stat(ctx->sidecar_path, &sidecar);

    if (ctx->disc && vfs_source_unchanged(&iso, &ctx->iso)) {
        const bool retry = ctx->sidecar_error != SACD_VFS_OK &&
                           ctx->sidecar_error != SACD_VFS_ERROR_FORMAT;

        if (retry || !vfs_source_unchanged(&sidecar, &ctx->sidecar)) {
            ctx->sidecar = sidecar;
            load_sidecar(ctx);
        }
        return SACD_VFS_OK;
    }
    if (ctx->load_error == SACD_VFS_ERROR_FORMAT && vfs_source_unchanged(&iso, &ctx->iso)) {
        return ctx->load_error;
    }

    if (!iso.is_file) {
        result = SACD_VFS_ERROR_NOT_FOUND;
    } else if (iso.size < MIN_IMAGE_SIZE) {
        result = SACD_VFS_ERROR_FORMAT;
    } else {
        result = vfs_disc_load(ctx->iso_path, &disc);
    }
    if (ctx->disc && vfs_disc_has_unsaved_edits(ctx->disc)) {
        if (!disc) {
            /* Nothing else has the edits. The next refresh tries again. */
            return result;
        }
        if (!vfs_disc_move_unsaved_edits(ctx->disc, disc)) {
            sa_log(NULL, SA_LOG_WARNING, "vfs: %s is another disc now, unsaved tags are lost\n",
                   ctx->iso_path);
        }
    }
    vfs_disc_free(ctx->disc);
    ctx->disc = disc;
    ctx->iso = iso;
    ctx->sidecar = sidecar;
    ctx->load_error = result;
    if (ctx->disc) {
        load_sidecar(ctx);
    }
    return result;
}

int vfs_set_image(sacd_vfs_ctx_t *ctx, const char *iso_path)
{
    sacd_vfs_close(ctx);
    ctx->iso_path = sa_strdup(iso_path);
    ctx->sidecar_path = sacd_sidecar_path(iso_path);
    if (!ctx->iso_path || !ctx->sidecar_path) {
        sacd_vfs_close(ctx);
        return SACD_VFS_ERROR_MEMORY;
    }
    return SACD_VFS_OK;
}

int sacd_vfs_open(sacd_vfs_ctx_t *ctx, const char *iso_path)
{
    int result;

    if (!ctx || !iso_path) {
        return SACD_VFS_ERROR_INVALID_PARAMETER;
    }
    result = vfs_set_image(ctx, iso_path);
    return result == SACD_VFS_OK ? sacd_vfs_refresh(ctx) : result;
}

int sacd_vfs_refresh(sacd_vfs_ctx_t *ctx)
{
    int result;

    if (!ctx) {
        return SACD_VFS_ERROR_INVALID_PARAMETER;
    }
    mtx_lock(&ctx->lock);
    result = refresh(ctx);
    mtx_unlock(&ctx->lock);
    return result;
}

/* =============================================================================
 * Contents
 * ===========================================================================*/

/** Return the area if the disc has it. The caller holds the lock. */
static vfs_area_info_t *get_area(sacd_vfs_ctx_t *ctx, sacd_vfs_area_t area)
{
    if (!ctx->disc || (unsigned)area >= VFS_AREA_COUNT || ctx->disc->areas[area].track_count == 0) {
        return NULL;
    }
    return &ctx->disc->areas[area];
}

static bool is_shown(sacd_vfs_ctx_t *ctx, sacd_vfs_area_t area)
{
    const sacd_vfs_area_t other =
        area == SACD_VFS_AREA_STEREO ? SACD_VFS_AREA_MULTICHANNEL : SACD_VFS_AREA_STEREO;

    return get_area(ctx, area) && (ctx->visible[area] || !get_area(ctx, other));
}

/** Find a track by number (1-based). The caller holds the lock. */
static int get_track(sacd_vfs_ctx_t *ctx, sacd_vfs_area_t area, uint8_t number,
                     vfs_track_t **track)
{
    vfs_area_info_t *info;

    if ((unsigned)area >= VFS_AREA_COUNT || number == 0) {
        return SACD_VFS_ERROR_INVALID_PARAMETER;
    }
    if (!ctx->disc) {
        return SACD_VFS_ERROR_NOT_OPEN;
    }
    info = get_area(ctx, area);
    if (!info || number > info->track_count) {
        return SACD_VFS_ERROR_NOT_FOUND;
    }
    *track = &info->tracks[number - 1];
    return SACD_VFS_OK;
}

int sacd_vfs_get_album_name(sacd_vfs_ctx_t *ctx, char *name, size_t size)
{
    int result = SACD_VFS_ERROR_NOT_OPEN;

    if (!ctx || !name || size == 0) {
        return SACD_VFS_ERROR_INVALID_PARAMETER;
    }
    mtx_lock(&ctx->lock);
    if (ctx->disc) {
        sa_strlcpy(name, ctx->disc->album_name, size);
        result = SACD_VFS_OK;
    }
    mtx_unlock(&ctx->lock);
    return result;
}

bool sacd_vfs_has_area(sacd_vfs_ctx_t *ctx, sacd_vfs_area_t area)
{
    bool result;

    if (!ctx) {
        return false;
    }
    mtx_lock(&ctx->lock);
    result = get_area(ctx, area) != NULL;
    mtx_unlock(&ctx->lock);
    return result;
}

int sacd_vfs_set_area_visibility(sacd_vfs_ctx_t *ctx, sacd_vfs_area_t area, bool visible)
{
    if (!ctx || (unsigned)area >= VFS_AREA_COUNT) {
        return SACD_VFS_ERROR_INVALID_PARAMETER;
    }
    mtx_lock(&ctx->lock);
    ctx->visible[area] = visible;
    mtx_unlock(&ctx->lock);
    return SACD_VFS_OK;
}

bool sacd_vfs_get_area_visibility(sacd_vfs_ctx_t *ctx, sacd_vfs_area_t area)
{
    bool visible;

    if (!ctx || (unsigned)area >= VFS_AREA_COUNT) {
        return true;
    }
    mtx_lock(&ctx->lock);
    visible = ctx->visible[area];
    mtx_unlock(&ctx->lock);
    return visible;
}

bool sacd_vfs_should_show_area(sacd_vfs_ctx_t *ctx, sacd_vfs_area_t area)
{
    bool shown;

    if (!ctx || (unsigned)area >= VFS_AREA_COUNT) {
        return false;
    }
    mtx_lock(&ctx->lock);
    shown = is_shown(ctx, area);
    mtx_unlock(&ctx->lock);
    return shown;
}

int sacd_vfs_get_track_count(sacd_vfs_ctx_t *ctx, sacd_vfs_area_t area, uint8_t *track_count)
{
    const vfs_area_info_t *info;
    int result = SACD_VFS_ERROR_NOT_OPEN;

    if (!ctx || !track_count || (unsigned)area >= VFS_AREA_COUNT) {
        return SACD_VFS_ERROR_INVALID_PARAMETER;
    }
    mtx_lock(&ctx->lock);
    if (ctx->disc) {
        info = get_area(ctx, area);
        result = info ? SACD_VFS_OK : SACD_VFS_ERROR_NOT_FOUND;
        *track_count = info ? info->track_count : 0;
    }
    mtx_unlock(&ctx->lock);
    return result;
}

int sacd_vfs_get_track_filename(sacd_vfs_ctx_t *ctx, sacd_vfs_area_t area, uint8_t track_num,
                                char *filename, size_t size)
{
    vfs_track_t *track;
    int result;

    if (!ctx || !filename || size == 0) {
        return SACD_VFS_ERROR_INVALID_PARAMETER;
    }
    mtx_lock(&ctx->lock);
    result = get_track(ctx, area, track_num, &track);
    if (result == SACD_VFS_OK) {
        sa_strlcpy(filename, track->name, size);
    }
    mtx_unlock(&ctx->lock);
    return result;
}

/** What a path leads to: the root, the album (depth 1), an area (2) or a track (3) */
typedef struct {
    int depth;
    sacd_vfs_area_t area;
    uint8_t track_num;
} node_t;

/** Split off the next part of a path; returns its length, 0 at the end. */
static size_t next_part(const char **path, const char **part)
{
    while (**path == '/') {
        (*path)++;
    }
    *part = *path;
    while (**path && **path != '/') {
        (*path)++;
    }
    return (size_t)(*path - *part);
}

static bool part_equals(const char *part, size_t length, const char *name)
{
    return strncmp(part, name, length) == 0 && name[length] == '\0';
}

static int find_node(sacd_vfs_ctx_t *ctx, const char *path, node_t *node)
{
    const char *part;
    size_t length;

    memset(node, 0, sizeof(*node));
    if (!ctx->disc) {
        return SACD_VFS_ERROR_NOT_OPEN;
    }
    while ((length = next_part(&path, &part)) > 0) {
        bool found = false;

        if (node->depth == 0) {
            found = part_equals(part, length, ctx->disc->album_name);
        } else if (node->depth == 1) {
            for (int i = 0; i < VFS_AREA_COUNT && !found; i++) {
                node->area = (sacd_vfs_area_t)i;
                found = part_equals(part, length, area_names[i]) && is_shown(ctx, node->area);
            }
        } else if (node->depth == 2) {
            const vfs_area_info_t *area = &ctx->disc->areas[node->area];

            for (int t = 0; t < area->track_count && !found; t++) {
                node->track_num = (uint8_t)(t + 1);
                found = part_equals(part, length, area->tracks[t].name);
            }
        }
        if (!found) {
            return SACD_VFS_ERROR_NOT_FOUND;
        }
        node->depth++;
    }
    return SACD_VFS_OK;
}

static void describe(const sacd_vfs_ctx_t *ctx, const node_t *node, sacd_vfs_entry_t *entry)
{
    const vfs_area_info_t *area = &ctx->disc->areas[node->area];
    const char *name = "/";

    memset(entry, 0, sizeof(*entry));
    entry->type = SACD_VFS_ENTRY_DIRECTORY;
    entry->area = node->depth >= 2 ? node->area : SACD_VFS_AREA_UNKNOWN;
    /* A tag edit must show as a change of the tracks and the folders around them */
    entry->mtime = SAMAX(ctx->iso.mtime, ctx->sidecar.mtime);
    entry->ctime = SAMAX(ctx->iso.ctime, ctx->sidecar.ctime);
    entry->atime = ctx->iso.atime;

    if (node->depth == 1) {
        name = ctx->disc->album_name;
    } else if (node->depth == 2) {
        name = area_names[node->area];
    } else if (node->depth == 3) {
        const vfs_track_t *track = &area->tracks[node->track_num - 1];
        dsf_layout_t layout;

        dsf_layout_init(&layout, area->channel_count, area->sample_rate, track->frame_count);
        name = track->name;
        entry->type = SACD_VFS_ENTRY_FILE;
        entry->size = dsf_layout_tag_offset(&layout) + vfs_track_tag(track)->size;
        entry->track_num = node->track_num;
    }
    sa_strlcpy(entry->name, name, sizeof(entry->name));
}

int sacd_vfs_stat(sacd_vfs_ctx_t *ctx, const char *path, sacd_vfs_entry_t *entry)
{
    node_t node;
    int result;

    if (!ctx || !path || !entry) {
        return SACD_VFS_ERROR_INVALID_PARAMETER;
    }
    mtx_lock(&ctx->lock);
    result = find_node(ctx, path, &node);
    if (result == SACD_VFS_OK) {
        describe(ctx, &node, entry);
    }
    mtx_unlock(&ctx->lock);
    return result;
}

int sacd_vfs_readdir(sacd_vfs_ctx_t *ctx, const char *path, sacd_vfs_readdir_callback_t callback,
                     void *userdata)
{
    sacd_vfs_entry_t *entries = NULL;
    node_t node;
    int count = 0;
    int result;

    if (!ctx || !path || !callback) {
        return SACD_VFS_ERROR_INVALID_PARAMETER;
    }
    mtx_lock(&ctx->lock);
    result = find_node(ctx, path, &node);
    if (result == SACD_VFS_OK && node.depth == 3) {
        result = SACD_VFS_ERROR_NOT_FOUND;
    }
    if (result == SACD_VFS_OK) {
        const int tracks = node.depth == 2 ? ctx->disc->areas[node.area].track_count : 0;

        entries = (sacd_vfs_entry_t *)sa_calloc((size_t)SAMAX(tracks, VFS_AREA_COUNT),
                                                sizeof(*entries));
        result = entries ? SACD_VFS_OK : SACD_VFS_ERROR_MEMORY;
    }
    if (result == SACD_VFS_OK) {
        node_t child = node;

        child.depth++;
        if (node.depth == 0) {
            describe(ctx, &child, &entries[count++]);
        } else if (node.depth == 1) {
            for (int i = 0; i < VFS_AREA_COUNT; i++) {
                child.area = (sacd_vfs_area_t)i;
                if (is_shown(ctx, child.area)) {
                    describe(ctx, &child, &entries[count++]);
                }
            }
        } else {
            for (int t = 1; t <= ctx->disc->areas[node.area].track_count; t++) {
                child.track_num = (uint8_t)t;
                describe(ctx, &child, &entries[count++]);
            }
        }
    }
    mtx_unlock(&ctx->lock);

    /* The callback may use the context, so it is called without the lock */
    if (result == SACD_VFS_OK) {
        while (result < count && callback(&entries[result], userdata) == 0) {
            result++;
        }
    }
    sa_free(entries);
    return result;
}

/* =============================================================================
 * Tags
 * ===========================================================================*/

int sacd_vfs_get_id3_tag(sacd_vfs_ctx_t *ctx, sacd_vfs_area_t area, uint8_t track_num,
                         uint8_t **buffer, size_t *size)
{
    vfs_track_t *track;
    int result;

    if (!ctx || !buffer || !size) {
        return SACD_VFS_ERROR_INVALID_PARAMETER;
    }
    *buffer = NULL;
    *size = 0;
    mtx_lock(&ctx->lock);
    result = get_track(ctx, area, track_num, &track);
    if (result == SACD_VFS_OK && vfs_track_tag(track)->size > 0) {
        const vfs_tag_t *tag = vfs_track_tag(track);

        *buffer = (uint8_t *)sa_memdup(tag->data, tag->size);
        *size = *buffer ? tag->size : 0;
        result = *buffer ? SACD_VFS_OK : SACD_VFS_ERROR_MEMORY;
    }
    mtx_unlock(&ctx->lock);
    return result;
}

static int copy_tag(const uint8_t *data, size_t size, vfs_tag_t *tag)
{
    tag->data = size ? (uint8_t *)sa_memdup(data, size) : NULL;
    tag->size = size;
    return tag->data || size == 0 ? SACD_VFS_OK : SACD_VFS_ERROR_MEMORY;
}

int sacd_vfs_set_id3_overlay(sacd_vfs_ctx_t *ctx, sacd_vfs_area_t area, uint8_t track_num,
                             const uint8_t *buffer, size_t size)
{
    vfs_track_t *track;
    vfs_tag_t tag;
    int result;

    if (!ctx || !buffer || size == 0) {
        return SACD_VFS_ERROR_INVALID_PARAMETER;
    }
    if (size > MAX_TAG_SIZE) {
        return SACD_VFS_ERROR_ACCESS;
    }
    mtx_lock(&ctx->lock);
    result = get_track(ctx, area, track_num, &track);
    if (result == SACD_VFS_OK) {
        result = copy_tag(buffer, size, &tag);
    }
    if (result == SACD_VFS_OK) {
        vfs_track_set_edit(track, tag);
        track->unsaved = true;
    }
    mtx_unlock(&ctx->lock);
    return result;
}

int sacd_vfs_clear_id3_overlay(sacd_vfs_ctx_t *ctx, sacd_vfs_area_t area, uint8_t track_num)
{
    vfs_track_t *track;
    int result;

    if (!ctx) {
        return SACD_VFS_ERROR_INVALID_PARAMETER;
    }
    mtx_lock(&ctx->lock);
    result = get_track(ctx, area, track_num, &track);
    if (result == SACD_VFS_OK && track->edited) {
        vfs_track_clear_edit(track);
        track->unsaved = true;
    }
    mtx_unlock(&ctx->lock);
    return result;
}

bool sacd_vfs_has_unsaved_id3_changes(sacd_vfs_ctx_t *ctx)
{
    bool result;

    if (!ctx) {
        return false;
    }
    mtx_lock(&ctx->lock);
    result = ctx->disc && vfs_disc_has_unsaved_edits(ctx->disc);
    mtx_unlock(&ctx->lock);
    return result;
}

/** Take over what others saved and make way for a new sidecar. The caller holds the lock. */
static int prepare_save(sacd_vfs_ctx_t *ctx)
{
    vfs_source_stat(ctx->sidecar_path, &ctx->sidecar);
    load_sidecar(ctx);
    if (ctx->sidecar_error == SACD_VFS_ERROR_FORMAT) {
        const int result = vfs_sidecar_set_aside(ctx->sidecar_path);

        if (result != SACD_VFS_OK) {
            return result;
        }
        /* What could be read of it is in no sidecar now */
        vfs_disc_mark_unsaved(ctx->disc);
        vfs_source_stat(ctx->sidecar_path, &ctx->sidecar);
        ctx->sidecar_error = SACD_VFS_OK;
    }
    return ctx->sidecar_error;
}

/** Write the sidecar file after prepare_save(). The caller holds the lock. */
static int save_edits(sacd_vfs_ctx_t *ctx)
{
    const char *name = ctx->iso_path;
    int result;

    for (const char *p = ctx->iso_path; *p; p++) {
        if (*p == '/' || *p == '\\') {
            name = p + 1;
        }
    }
    result = vfs_sidecar_save(ctx->sidecar_path, name, ctx->disc);
    if (result == SACD_VFS_OK) {
        vfs_disc_mark_saved(ctx->disc);
        vfs_source_stat(ctx->sidecar_path, &ctx->sidecar);
    }
    return result;
}

int sacd_vfs_save_id3_overlay(sacd_vfs_ctx_t *ctx)
{
    int result = SACD_VFS_OK;

    if (!ctx) {
        return SACD_VFS_ERROR_INVALID_PARAMETER;
    }
    mtx_lock(&ctx->lock);
    if (!ctx->disc) {
        result = SACD_VFS_ERROR_NOT_OPEN;
    } else if (vfs_disc_has_unsaved_edits(ctx->disc)) {
        result = prepare_save(ctx);
        if (result == SACD_VFS_OK) {
            result = save_edits(ctx);
        }
    }
    mtx_unlock(&ctx->lock);
    return result;
}

/** Make the tag of a file the tag of its track, or change nothing on failure. */
static int commit_tag(sacd_vfs_file_t *file)
{
    sacd_vfs_ctx_t *ctx = file->ctx;
    vfs_track_t *track;
    vfs_tag_t tag;
    int result = copy_tag(file->tag, file->tag_size, &tag);

    if (result != SACD_VFS_OK) {
        return result;
    }
    mtx_lock(&ctx->lock);
    result = refresh(ctx);
    if (result == SACD_VFS_OK && !vfs_source_unchanged(&ctx->iso, &file->iso)) {
        result = SACD_VFS_ERROR_IO;
    }
    if (result == SACD_VFS_OK) {
        result = get_track(ctx, file->source.area, file->source.track_number, &track);
    }
    if (result == SACD_VFS_OK) {
        result = prepare_save(ctx);
    }
    if (result == SACD_VFS_OK) {
        const vfs_track_t old = *track;

        track->edited_tag = tag;
        track->edited = true;
        result = save_edits(ctx);
        if (result == SACD_VFS_OK) {
            tag = old.edited_tag;
        } else {
            *track = old;
        }
    }
    mtx_unlock(&ctx->lock);
    sa_free(tag.data);
    return result;
}

/* =============================================================================
 * Files
 * ===========================================================================*/

int sacd_vfs_file_open(sacd_vfs_ctx_t *ctx, const char *path, sacd_vfs_file_t **file)
{
    return sacd_vfs_file_open_mt(ctx, path, NULL, file);
}

int sacd_vfs_file_open_mt(sacd_vfs_ctx_t *ctx, const char *path, sa_tpool *pool,
                          sacd_vfs_file_t **file)
{
    sacd_vfs_file_t *f;
    node_t node;
    int result;

    if (!ctx || !path || !file) {
        return SACD_VFS_ERROR_INVALID_PARAMETER;
    }
    *file = NULL;
    f = (sacd_vfs_file_t *)sa_calloc(1, sizeof(*f));
    if (!f) {
        return SACD_VFS_ERROR_MEMORY;
    }
    if (mtx_init(&f->lock, mtx_plain) != thrd_success) {
        sa_free(f);
        return SACD_VFS_ERROR_MEMORY;
    }
    f->ctx = ctx;
    f->pool = pool;

    mtx_lock(&ctx->lock);
    result = find_node(ctx, path, &node);
    if (result == SACD_VFS_OK && node.depth != 3) {
        result = SACD_VFS_ERROR_NOT_FOUND;
    }
    if (result == SACD_VFS_OK) {
        const vfs_area_info_t *area = &ctx->disc->areas[node.area];
        const vfs_track_t *track = &area->tracks[node.track_num - 1];
        vfs_tag_t tag;

        f->iso = ctx->iso;
        f->source.iso_path = ctx->iso_path;
        f->source.area = node.area;
        f->source.track_number = node.track_num;
        f->source.first_frame = track->first_frame;
        f->source.frame_count = track->frame_count;
        f->source.channels = area->channel_count;
        f->source.frame_format = area->frame_format;
        dsf_layout_init(&f->layout, area->channel_count, area->sample_rate, track->frame_count);
        result = copy_tag(vfs_track_tag(track)->data, vfs_track_tag(track)->size, &tag);
        f->tag = tag.data;
        f->tag_size = tag.size;
        f->tag_capacity = tag.size;
    }
    mtx_unlock(&ctx->lock);

    if (result != SACD_VFS_OK) {
        mtx_destroy(&f->lock);
        sa_free(f);
        return result;
    }
    *file = f;
    return SACD_VFS_OK;
}

int sacd_vfs_file_flush(sacd_vfs_file_t *file)
{
    int result = SACD_VFS_OK;

    if (!file) {
        return SACD_VFS_ERROR_INVALID_PARAMETER;
    }
    mtx_lock(&file->lock);
    if (file->tag_changed) {
        result = commit_tag(file);
        file->tag_changed = result != SACD_VFS_OK;
    }
    mtx_unlock(&file->lock);
    return result;
}

int sacd_vfs_file_close(sacd_vfs_file_t *file)
{
    int result;

    if (!file) {
        return SACD_VFS_ERROR_INVALID_PARAMETER;
    }
    result = sacd_vfs_file_flush(file);
    vfs_audio_close(file->audio);
    sa_free(file->tag);
    mtx_destroy(&file->lock);
    sa_free(file);
    return result;
}

int sacd_vfs_file_get_info(sacd_vfs_file_t *file, sacd_vfs_file_info_t *info)
{
    const dsf_layout_t *layout;

    if (!file || !info) {
        return SACD_VFS_ERROR_INVALID_PARAMETER;
    }
    layout = &file->layout;
    memset(info, 0, sizeof(*info));
    info->header_size = DSF_HEADER_SIZE;
    info->audio_data_size = layout->audio_size;
    info->metadata_offset = dsf_layout_tag_offset(layout);
    info->channel_count = layout->channels;
    info->sample_rate = layout->sample_rate;
    info->sample_count = (uint64_t)layout->frames * SACD_FRAME_SIZE_64 * 8;
    info->duration_seconds = (double)layout->frames / SACD_FRAMES_PER_SEC;
    info->frame_format = file->source.frame_format;
    mtx_lock(&file->lock);
    info->metadata_size = file->tag_size;
    mtx_unlock(&file->lock);
    info->total_size = info->metadata_offset + info->metadata_size;
    return SACD_VFS_OK;
}

static int open_audio(sacd_vfs_file_t *file)
{
    vfs_source_info_t iso;

    if (file->audio) {
        return SACD_VFS_OK;
    }
    /* The frame numbers are only valid for the image that was there at open */
    vfs_source_stat(file->source.iso_path, &iso);
    if (!vfs_source_unchanged(&iso, &file->iso)) {
        return SACD_VFS_ERROR_IO;
    }
    return vfs_audio_open(&file->source, file->pool, &file->audio);
}

static int read_audio(sacd_vfs_file_t *file, uint64_t offset, uint8_t *out, size_t size)
{
    while (size > 0) {
        dsf_run_t run;
        uint32_t count;

        dsf_layout_find(&file->layout, offset, &run);
        count = (uint32_t)SAMIN(size, run.count);
        if (run.frame >= file->layout.frames) {
            memset(out, 0, count);
        } else {
            const int result = open_audio(file);
            const uint8_t *frame =
                result == SACD_VFS_OK ? vfs_audio_get_frame(file->audio, run.frame) : NULL;

            if (!frame) {
                return result != SACD_VFS_OK ? result : SACD_VFS_ERROR_MEMORY;
            }
            dsf_layout_copy(&file->layout, &run, frame, count, out);
        }
        offset += count;
        out += count;
        size -= count;
    }
    return SACD_VFS_OK;
}

/** Read from an offset. The caller holds the lock. */
static int read_at(sacd_vfs_file_t *file, uint8_t *out, size_t size, uint64_t offset,
                   size_t *bytes_read)
{
    const uint64_t tag_offset = dsf_layout_tag_offset(&file->layout);
    const uint64_t total = tag_offset + file->tag_size;
    size_t done = 0;

    *bytes_read = 0;
    if (offset >= total) {
        return SACD_VFS_OK;
    }
    size = (size_t)SAMIN(size, total - offset);

    if (offset < DSF_HEADER_SIZE) {
        uint8_t header[DSF_HEADER_SIZE];

        dsf_layout_write_header(&file->layout, file->tag_size, header);
        done = (size_t)SAMIN(size, DSF_HEADER_SIZE - offset);
        memcpy(out, header + offset, done);
    }
    if (done < size && offset + done < tag_offset) {
        const size_t count = (size_t)SAMIN(size - done, tag_offset - (offset + done));
        const int result = read_audio(file, offset + done - DSF_HEADER_SIZE, out + done, count);

        if (result != SACD_VFS_OK) {
            return result;
        }
        done += count;
    }
    if (done < size) {
        memcpy(out + done, file->tag + (offset + done - tag_offset), size - done);
    }
    *bytes_read = size;
    return SACD_VFS_OK;
}

int sacd_vfs_file_pread(sacd_vfs_file_t *file, uint8_t *buffer, size_t size, uint64_t offset,
                        size_t *bytes_read)
{
    int result;

    if (!file || !buffer || !bytes_read) {
        return SACD_VFS_ERROR_INVALID_PARAMETER;
    }
    mtx_lock(&file->lock);
    result = read_at(file, buffer, size, offset, bytes_read);
    mtx_unlock(&file->lock);
    return result;
}

int sacd_vfs_file_read(sacd_vfs_file_t *file, uint8_t *buffer, size_t size, size_t *bytes_read)
{
    int result;

    if (!file || !buffer || !bytes_read) {
        return SACD_VFS_ERROR_INVALID_PARAMETER;
    }
    mtx_lock(&file->lock);
    result = read_at(file, buffer, size, file->position, bytes_read);
    file->position += *bytes_read;
    mtx_unlock(&file->lock);
    return result == SACD_VFS_OK && size > 0 && *bytes_read == 0 ? SACD_VFS_ERROR_EOF : result;
}

int sacd_vfs_file_seek(sacd_vfs_file_t *file, int64_t offset, int whence)
{
    int result = SACD_VFS_OK;
    int64_t base = 0;

    if (!file || (whence != SEEK_SET && whence != SEEK_CUR && whence != SEEK_END)) {
        return SACD_VFS_ERROR_INVALID_PARAMETER;
    }
    mtx_lock(&file->lock);
    if (whence == SEEK_CUR) {
        base = (int64_t)file->position;
    } else if (whence == SEEK_END) {
        base = (int64_t)(dsf_layout_tag_offset(&file->layout) + file->tag_size);
    }
    if (offset < -base || offset > INT64_MAX - base) {
        result = SACD_VFS_ERROR_SEEK;
    } else {
        file->position = (uint64_t)(base + offset);
    }
    mtx_unlock(&file->lock);
    return result;
}

int sacd_vfs_file_tell(sacd_vfs_file_t *file, uint64_t *position)
{
    if (!file || !position) {
        return SACD_VFS_ERROR_INVALID_PARAMETER;
    }
    mtx_lock(&file->lock);
    *position = file->position;
    mtx_unlock(&file->lock);
    return SACD_VFS_OK;
}

/** Change the size of the tag in memory; new bytes are 0. The caller holds the lock. */
static int resize_tag(sacd_vfs_file_t *file, uint64_t size)
{
    if (size > MAX_TAG_SIZE) {
        return SACD_VFS_ERROR_ACCESS;
    }
    if (size > file->tag_capacity) {
        const size_t capacity = SAMAX((size_t)size, SAMIN(file->tag_capacity * 2, MAX_TAG_SIZE));
        uint8_t *tag = (uint8_t *)sa_realloc(file->tag, capacity);

        if (!tag) {
            return SACD_VFS_ERROR_MEMORY;
        }
        file->tag = tag;
        file->tag_capacity = capacity;
    }
    if (size > file->tag_size) {
        memset(file->tag + file->tag_size, 0, (size_t)size - file->tag_size);
    }
    if (size != file->tag_size) {
        file->tag_size = (size_t)size;
        file->tag_changed = true;
    }
    return SACD_VFS_OK;
}

int sacd_vfs_file_write(sacd_vfs_file_t *file, const uint8_t *buffer, size_t size, uint64_t offset)
{
    uint64_t tag_offset, end;
    int result = SACD_VFS_OK;

    if (!file || !buffer || size > UINT64_MAX - offset) {
        return SACD_VFS_ERROR_INVALID_PARAMETER;
    }
    tag_offset = dsf_layout_tag_offset(&file->layout);
    end = offset + size;
    if (end <= tag_offset) {
        return SACD_VFS_OK;
    }
    if (offset < tag_offset) {
        buffer += tag_offset - offset;
        offset = tag_offset;
    }
    mtx_lock(&file->lock);
    if (end - tag_offset > file->tag_size) {
        result = resize_tag(file, end - tag_offset);
    }
    if (result == SACD_VFS_OK) {
        memcpy(file->tag + (offset - tag_offset), buffer, (size_t)(end - offset));
        file->tag_changed = true;
    }
    mtx_unlock(&file->lock);
    return result;
}

int sacd_vfs_file_truncate(sacd_vfs_file_t *file, uint64_t size)
{
    uint64_t tag_offset;
    int result;

    if (!file) {
        return SACD_VFS_ERROR_INVALID_PARAMETER;
    }
    tag_offset = dsf_layout_tag_offset(&file->layout);
    mtx_lock(&file->lock);
    result = resize_tag(file, size > tag_offset ? size - tag_offset : 0);
    mtx_unlock(&file->lock);
    return result;
}
