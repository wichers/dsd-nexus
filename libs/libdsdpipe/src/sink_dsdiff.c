/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief DSDIFF sink implementation using libdsdiff
 * Supports per-track and edit master modes.
 * Standard headers first, before platform-specific ones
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

#include <math.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#include "dsdpipe_internal.h"

#include <libdsdiff/dsdiff.h>
#include <libsautil/mem.h>
#include <libsautil/sa_path.h>
#include <libsautil/sastring.h>

/*============================================================================
 * Constants
 *============================================================================*/

/** Maximum filename length */
#define MAX_FILENAME_SIZE   1024

/*============================================================================
 * DSDIFF Sink Context
 *============================================================================*/

typedef struct dsdpipe_sink_dsdiff_ctx_s {
    /* Configuration */
    char *base_path;                    /**< Base output path */
    bool write_dst;                     /**< Keep DST compression */
    bool edit_master;                   /**< Create edit master */
    int id3_version;                     /**< Of the ID3 tags, 0 for none */
    uint8_t track_selection_count;      /**< Track count for edit master renumbering */
    dsdpipe_track_format_t track_filename_format; /**< Track filename format */

    /* Current state */
    dsdiff_t *dsdiff_handle;            /**< File being written, NULL if none */
    dsdpipe_format_t format;           /**< Audio format */
    uint8_t current_track;              /**< Current track number (1-based) */
    bool track_is_open;                 /**< Between track start and end */

    /* Sample position tracking (for edit master markers) */
    uint64_t current_sample;            /**< Current sample position */
    bool stop_pending;                  /**< The last track ended here, without a pause */
    uint64_t id_hash;                   /**< Of what the Edited Master ID identifies */

    /* Album metadata (cached for DIIN) */
    dsdpipe_metadata_t album_metadata; /**< Cached album metadata */
    bool have_album_metadata;           /**< Whether album metadata is set */

    /* Current track metadata */
    dsdpipe_metadata_t track_metadata; /**< Current track metadata */

    /* Statistics */
    uint64_t frames_written;            /**< Total frames written */
    uint64_t bytes_written;             /**< Total bytes written */
    uint64_t tracks_written;            /**< Total tracks written */

    /* State flags */
    bool is_open;                       /**< Whether sink is open */
} dsdpipe_sink_dsdiff_ctx_t;

/*============================================================================
 * Helper Functions
 *============================================================================*/

/**
 * @brief Map channel count to DSDIFF loudspeaker configuration
 */
static dsdiff_loudspeaker_config_t get_loudspeaker_config(uint16_t channel_count)
{
    switch (channel_count) {
        case 2:  return DSDIFF_LS_CONFIG_STEREO;
        case 5:  return DSDIFF_LS_CONFIG_MULTI5;
        case 6:  return DSDIFF_LS_CONFIG_MULTI6;
        default: return DSDIFF_LS_CONFIG_INVALID;
    }
}

/**
 * @brief Convert sample position to DSDIFF timecode
 */
static void samples_to_timecode(uint64_t samples, uint32_t sample_rate,
                                dsdiff_timecode_t *tc)
{
    uint64_t total_seconds;
    uint32_t remaining_samples;

    if (sample_rate == 0) {
        memset(tc, 0, sizeof(dsdiff_timecode_t));
        return;
    }

    total_seconds = samples / sample_rate;
    remaining_samples = (uint32_t)(samples % sample_rate);

    tc->hours = (uint16_t)(total_seconds / 3600);
    tc->minutes = (uint8_t)((total_seconds % 3600) / 60);
    tc->seconds = (uint8_t)(total_seconds % 60);
    tc->samples = remaining_samples;
}

/**
 * @brief Get DSDIFF audio type from dsdpipe format
 */
static dsdiff_audio_type_t get_audio_type(const dsdpipe_format_t *format, bool write_dst)
{
    if (write_dst && format->type == DSDPIPE_FORMAT_DST) {
        return DSDIFF_AUDIO_DST;
    }
    return DSDIFF_AUDIO_DSD;
}

/**
 * @brief Generate output filename for a track (per-track mode)
 *
 * Uses dsdpipe_get_track_filename() for the name and sa_make_path()
 * to construct the filesystem path.
 *
 * @param base_path Base output directory
 * @param metadata Track metadata (may be NULL)
 * @param format Track filename format
 * @return Allocated filename string, or NULL on error
 */
static char *generate_track_filename(const char *base_path,
                                     const dsdpipe_metadata_t *metadata,
                                     dsdpipe_track_format_t format)
{
    if (!base_path) {
        return NULL;
    }

    char *track_name = dsdpipe_get_track_filename(metadata, format);
    if (!track_name) {
        uint8_t track_num = metadata ? metadata->track_number : 0;
        track_name = sa_asprintf("%02u", track_num);
        if (!track_name) {
            return NULL;
        }
    }

    char *full_path = sa_make_path(base_path, NULL, track_name, "dff");
    sa_free(track_name);
    return full_path;
}

/**
 * @brief Generate output filename for edit master
 *
 * Uses dsdpipe_get_album_dir() to produce "Artist - Album" format
 * (matching CUE/XML naming), with "edit_master" as fallback.
 */
static char *generate_edit_master_filename(const char *base_path,
                                           const dsdpipe_metadata_t *metadata)
{
    if (!base_path) {
        return NULL;
    }

    const char *name = "edit_master";
    char *album_name = NULL;

    if (metadata) {
        album_name = dsdpipe_get_album_dir(metadata,
                                            DSDPIPE_ALBUM_ARTIST_TITLE);
    }

    char *result = sa_make_path(base_path, NULL,
                                album_name ? album_name : name, "dff");
    sa_free(album_name);
    return result;
}

/**
 * @brief Set DIIN metadata (disc artist, title) on DSDIFF file
 */
static int set_diin_metadata(dsdiff_t *handle, const dsdpipe_metadata_t *metadata)
{
    int result = DSDIFF_SUCCESS;

    if (metadata->album_artist && metadata->album_artist[0]) {
        result = dsdiff_set_disc_artist(handle, metadata->album_artist);
    }

    if (result == DSDIFF_SUCCESS && metadata->album_title && metadata->album_title[0]) {
        result = dsdiff_set_disc_title(handle, metadata->album_title);
    }

    return result;
}

/**
 * @brief Add standard comments to DSDIFF file
 */
static int add_standard_comments(dsdiff_t *handle, const dsdpipe_metadata_t *metadata)
{
    dsdiff_comment_t comment = {0};
    char comment_text[512];
    int result;

    /* Comment 1: Source information */
    /* Use metadata date if available, otherwise use zeros */
    if (metadata) {
        comment.year = metadata->year;
        comment.month = metadata->month;
        comment.day = metadata->day;
    }
    comment.hour = 0;
    comment.minute = 0;
    comment.comment_type = DSDIFF_COMMENT_TYPE_GENERAL;
    comment.comment_ref = 0;

    /* Titles can exceed the buffer: snprintf truncates, sprintf_s would abort */
    snprintf(comment_text, sizeof(comment_text),
             "Source: %s",
             (metadata && metadata->album_title) ? metadata->album_title : "Unknown");
    comment.text_length = (uint32_t)strlen(comment_text);
    comment.text = comment_text;
    result = dsdiff_add_comment(handle, &comment);
    if (result != DSDIFF_SUCCESS) {
        return result;
    }

    /* Comment 2: Generator information */
    comment.comment_type = DSDIFF_COMMENT_TYPE_FILE_HISTORY;
    comment.comment_ref = DSDIFF_HISTORY_CREATE_MACHINE;

    snprintf(comment_text, sizeof(comment_text), "Created by libdsdpipe");
    comment.text_length = (uint32_t)strlen(comment_text);
    comment.text = comment_text;
    return dsdiff_add_comment(handle, &comment);
}

/** @brief FNV-1a hash of some more bytes */
static uint64_t hash_bytes(uint64_t hash, const void *data, size_t size)
{
    const uint8_t *bytes = (const uint8_t *)data;

    for (size_t i = 0; i < size; i++) {
        hash = (hash ^ bytes[i]) * UINT64_C(0x100000001b3);
    }
    return hash;
}

static uint64_t hash_text(uint64_t hash, const char *text)
{
    /* With the terminator, so that "a", "bc" differs from "ab", "c" */
    return text ? hash_bytes(hash, text, strlen(text) + 1) : hash_bytes(hash, "", 1);
}

static uint64_t hash_number(uint64_t hash, uint64_t number)
{
    char text[24];

    snprintf(text, sizeof(text), "%llu", (unsigned long long)number);
    return hash_text(hash, text);
}

/**
 * @brief Add a marker (edit master mode)
 *
 * The time is one frame late and the offset takes that back. Authoring programs
 * see markers without an offset as those of an old Edit Master, and warn about it.
 */
static int add_marker(dsdpipe_sink_dsdiff_ctx_t *ctx, dsdiff_mark_type_t type,
                      uint64_t sample_pos, const char *text)
{
    const uint32_t frame_samples = ctx->format.sample_rate / ctx->format.frame_rate;
    dsdiff_marker_t marker = {0};

    samples_to_timecode(sample_pos + frame_samples, ctx->format.sample_rate, &marker.time);
    marker.offset = -(int32_t)frame_samples;
    marker.mark_type = type;
    marker.mark_channel = DSDIFF_MARK_CHANNEL_ALL;
    marker.track_flags = DSDIFF_TRACK_FLAG_NONE;
    if (text && text[0]) {
        marker.text_length = (uint32_t)strlen(text);
        marker.marker_text = (char *)text;
    }

    ctx->id_hash = hash_number(ctx->id_hash, type);
    ctx->id_hash = hash_number(ctx->id_hash, sample_pos);
    ctx->id_hash = hash_text(ctx->id_hash, text);

    return (dsdiff_add_dsd_marker(ctx->dsdiff_handle, &marker) == DSDIFF_SUCCESS)
           ? DSDPIPE_OK : DSDPIPE_ERROR_FILE_WRITE;
}

/**
 * @brief Add what an Edit Master needs in front of its first track
 */
static int begin_edit_master(dsdpipe_sink_dsdiff_ctx_t *ctx)
{
    ctx->id_hash = UINT64_C(0xcbf29ce484222325);
    ctx->id_hash = hash_text(ctx->id_hash, ctx->album_metadata.album_artist);
    ctx->id_hash = hash_text(ctx->id_hash, ctx->album_metadata.album_title);
    ctx->id_hash = hash_text(ctx->id_hash, ctx->album_metadata.catalog_number);
    ctx->id_hash = hash_number(ctx->id_hash, ctx->format.channel_count);
    ctx->id_hash = hash_number(ctx->id_hash, ctx->format.sample_rate);
    ctx->id_hash = hash_number(ctx->id_hash, get_audio_type(&ctx->format, ctx->write_dst));

    return add_marker(ctx, DSDIFF_MARK_PROGRAM_START, 0, NULL);
}

/**
 * @brief Add the end of the last track and the Edited Master ID
 *
 * The ID depends only on the contents, so that converting again gives the same file.
 */
static int end_edit_master(dsdpipe_sink_dsdiff_ctx_t *ctx)
{
    char id[17];

    if (ctx->stop_pending) {
        ctx->stop_pending = false;
        int result = add_marker(ctx, DSDIFF_MARK_TRACK_STOP, ctx->current_sample, NULL);
        if (result != DSDPIPE_OK) {
            return result;
        }
    }

    snprintf(id, sizeof(id), "%016llx", (unsigned long long)ctx->id_hash);
    return (dsdiff_set_emid(ctx->dsdiff_handle, id) == DSDIFF_SUCCESS)
           ? DSDPIPE_OK : DSDPIPE_ERROR_FILE_WRITE;
}

/**
 * @brief Finalize and close the file being written, if any
 */
static int close_file(dsdpipe_sink_dsdiff_ctx_t *ctx)
{
    if (!ctx->dsdiff_handle) {
        return DSDPIPE_OK;
    }

    int master_result = ctx->edit_master ? end_edit_master(ctx) : DSDPIPE_OK;
    int finalize_result = dsdiff_finalize(ctx->dsdiff_handle);
    int close_result = dsdiff_close(ctx->dsdiff_handle);

    ctx->dsdiff_handle = NULL;
    ctx->track_is_open = false;

    if (finalize_result != DSDIFF_SUCCESS || close_result != DSDIFF_SUCCESS) {
        return DSDPIPE_ERROR_FILE_WRITE;
    }
    return master_result;
}

/** @brief The ID3 tag of a file, not of one of its tracks */
#define FILE_TAG UINT32_MAX

/**
 * @brief Store metadata as the ID3 tag of the file or of a track
 * @param track_index 0-based index of the track, or FILE_TAG
 * @param version 3 for ID3v2.3 or 4 for ID3v2.4
 */
static int set_id3_tag(dsdiff_t *handle, uint32_t track_index,
                       const dsdpipe_metadata_t *metadata, uint8_t track_number, int version)
{
    uint8_t *data = NULL;
    size_t size = 0;
    int result = dsdpipe_id3_render_version(metadata, track_number, version, &data, &size);

    if (result != DSDPIPE_OK) {
        return result;
    }

    if (track_index == FILE_TAG) {
        result = dsdiff_set_id3_tag(handle, data, (uint32_t)size);
    } else {
        result = dsdiff_set_track_id3_tag(handle, track_index, data, (uint32_t)size);
    }
    free(data);

    if (result == DSDIFF_ERROR_OUT_OF_MEMORY) {
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }
    return (result == DSDIFF_SUCCESS) ? DSDPIPE_OK : DSDPIPE_ERROR_FILE_WRITE;
}

/**
 * @brief Create and open a new DSDIFF file
 * @param ctx Sink context
 * @param filename Output filename
 * @param metadata Metadata to write
 * @param track_number Track number for ID3 tag (0 for album-only)
 */
static int create_dsdiff_file(dsdpipe_sink_dsdiff_ctx_t *ctx, const char *filename,
                              const dsdpipe_metadata_t *metadata, uint8_t track_number)
{
    dsdiff_audio_type_t audio_type;
    int result;

    /* Allocate DSDIFF handle */
    result = dsdiff_new(&ctx->dsdiff_handle);
    if (result != DSDIFF_SUCCESS) {
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }

    /* Determine audio type */
    audio_type = get_audio_type(&ctx->format, ctx->write_dst);

    if (ctx->edit_master) {
        /* Can only be set before the file is created */
        const dsdiff_timecode_t start = {0};
        dsdiff_set_start_timecode(ctx->dsdiff_handle, &start);
    }

    /* Create DSDIFF file */
    result = dsdiff_create(ctx->dsdiff_handle, filename, audio_type,
                           ctx->format.channel_count, 1, ctx->format.sample_rate);
    if (result != DSDIFF_SUCCESS) {
        dsdiff_close(ctx->dsdiff_handle);
        ctx->dsdiff_handle = NULL;
        return DSDPIPE_ERROR_SINK_OPEN;
    }

    /* Set loudspeaker configuration */
    dsdiff_set_loudspeaker_config(ctx->dsdiff_handle,
                                  get_loudspeaker_config(ctx->format.channel_count));

    /* Set DST frame rate if using DST */
    if (audio_type == DSDIFF_AUDIO_DST) {
        dsdiff_set_dst_frame_rate(ctx->dsdiff_handle, (uint16_t)ctx->format.frame_rate);
    }

    /* Set DIIN metadata */
    if (metadata) {
        result = set_diin_metadata(ctx->dsdiff_handle, metadata);
    } else if (ctx->have_album_metadata) {
        result = set_diin_metadata(ctx->dsdiff_handle, &ctx->album_metadata);
    }

    /* Add standard comments */
    if (result == DSDIFF_SUCCESS) {
        result = add_standard_comments(ctx->dsdiff_handle,
                                       ctx->have_album_metadata ? &ctx->album_metadata : metadata);
    }
    if (result != DSDIFF_SUCCESS) {
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }

    /* Set ID3 tag if enabled */
    if (ctx->id3_version) {
        const dsdpipe_metadata_t *meta = metadata;
        if (!meta && ctx->have_album_metadata) {
            meta = &ctx->album_metadata;
        }
        if (meta) {
            return set_id3_tag(ctx->dsdiff_handle, FILE_TAG, meta,
                               track_number > 0 ? track_number : 1, ctx->id3_version);
        }
    }

    return DSDPIPE_OK;
}

/*============================================================================
 * Sink Operations
 *============================================================================*/

static int dsdiff_sink_open(void *ctx, const char *path,
                            const dsdpipe_format_t *format,
                            const dsdpipe_metadata_t *metadata)
{
    dsdpipe_sink_dsdiff_ctx_t *dsdiff_ctx = (dsdpipe_sink_dsdiff_ctx_t *)ctx;

    if (!dsdiff_ctx || !path || !format) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    /* Store base path */
    dsdiff_ctx->base_path = dsdpipe_strdup(path);
    if (!dsdiff_ctx->base_path) {
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }

    /* Ensure output directory exists */
    if (sa_mkdir_p(path, NULL, 0755) != 0) {
        sa_free(dsdiff_ctx->base_path);
        dsdiff_ctx->base_path = NULL;
        return DSDPIPE_ERROR_FILE_CREATE;
    }

    /* Store format */
    dsdiff_ctx->format = *format;

    /* Initialize statistics */
    dsdiff_ctx->frames_written = 0;
    dsdiff_ctx->bytes_written = 0;
    dsdiff_ctx->tracks_written = 0;
    dsdiff_ctx->current_sample = 0;
    dsdiff_ctx->stop_pending = false;

    /* Cache album metadata */
    if (metadata) {
        int result = dsdpipe_metadata_copy(&dsdiff_ctx->album_metadata, metadata);
        if (result != DSDPIPE_OK) {
            return result;
        }
        dsdiff_ctx->have_album_metadata = true;
    }

    /* In edit master mode, create the single output file now */
    if (dsdiff_ctx->edit_master) {
        char *filename = generate_edit_master_filename(path,
            dsdiff_ctx->have_album_metadata ? &dsdiff_ctx->album_metadata : metadata);
        if (!filename) {
            return DSDPIPE_ERROR_OUT_OF_MEMORY;
        }

        int result = create_dsdiff_file(dsdiff_ctx, filename, metadata, 0);
        sa_free(filename);

        if (result != DSDPIPE_OK) {
            return result;
        }

        result = begin_edit_master(dsdiff_ctx);
        if (result != DSDPIPE_OK) {
            return result;
        }
    }

    dsdiff_ctx->is_open = true;
    return DSDPIPE_OK;
}

static void dsdiff_sink_close(void *ctx)
{
    dsdpipe_sink_dsdiff_ctx_t *dsdiff_ctx = (dsdpipe_sink_dsdiff_ctx_t *)ctx;

    if (!dsdiff_ctx) {
        return;
    }

    close_file(dsdiff_ctx);
    dsdpipe_metadata_free(&dsdiff_ctx->track_metadata);

    /* Free album metadata */
    if (dsdiff_ctx->have_album_metadata) {
        dsdpipe_metadata_free(&dsdiff_ctx->album_metadata);
        dsdiff_ctx->have_album_metadata = false;
    }

    /* Free base path */
    if (dsdiff_ctx->base_path) {
        sa_free(dsdiff_ctx->base_path);
        dsdiff_ctx->base_path = NULL;
    }

    dsdiff_ctx->is_open = false;
}

static int dsdiff_sink_track_start(void *ctx, uint8_t track_number,
                                   const dsdpipe_metadata_t *metadata)
{
    dsdpipe_sink_dsdiff_ctx_t *dsdiff_ctx = (dsdpipe_sink_dsdiff_ctx_t *)ctx;
    int result;

    if (!dsdiff_ctx) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    if (!dsdiff_ctx->is_open) {
        return DSDPIPE_ERROR_NOT_CONFIGURED;
    }

    dsdiff_ctx->current_track = track_number;

    /* Store track metadata */
    if (metadata) {
        result = dsdpipe_metadata_copy(&dsdiff_ctx->track_metadata, metadata);
        if (result != DSDPIPE_OK) {
            return result;
        }
    }

    if (dsdiff_ctx->edit_master) {
        /* This also ends the track before it: two markers may not have the same time */
        dsdiff_ctx->stop_pending = false;
        result = add_marker(dsdiff_ctx, DSDIFF_MARK_TRACK_START, dsdiff_ctx->current_sample,
                            metadata ? metadata->track_title : NULL);
        if (result != DSDPIPE_OK) {
            return result;
        }
        dsdiff_ctx->track_is_open = true;
    } else {
        /* Per-track mode: create new file */
        close_file(dsdiff_ctx);

        char *filename = generate_track_filename(dsdiff_ctx->base_path, metadata,
                                                 dsdiff_ctx->track_filename_format);
        if (!filename) {
            return DSDPIPE_ERROR_OUT_OF_MEMORY;
        }

        result = create_dsdiff_file(dsdiff_ctx, filename, metadata,
                                    dsdpipe_number_in_album(metadata, track_number));
        sa_free(filename);

        if (result != DSDPIPE_OK) {
            return result;
        }

        dsdiff_ctx->track_is_open = true;
    }

    return DSDPIPE_OK;
}

static int dsdiff_sink_track_end(void *ctx, uint8_t track_number)
{
    dsdpipe_sink_dsdiff_ctx_t *dsdiff_ctx = (dsdpipe_sink_dsdiff_ctx_t *)ctx;

    if (!dsdiff_ctx) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    if (!dsdiff_ctx->track_is_open || !dsdiff_ctx->dsdiff_handle) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    (void)track_number;  /* Unused, we track current_track internally */

    int result;
    if (dsdiff_ctx->edit_master) {
        /* A kept pause belongs to the track, but comes after its TRACK_STOP marker */
        uint64_t pause_samples = (uint64_t)llround(dsdiff_ctx->track_metadata.pause_seconds *
                                                   dsdiff_ctx->format.sample_rate);
        result = DSDPIPE_OK;
        if (pause_samples > 0) {
            result = add_marker(dsdiff_ctx, DSDIFF_MARK_TRACK_STOP,
                                dsdiff_ctx->current_sample - pause_samples, NULL);
        } else {
            dsdiff_ctx->stop_pending = true;
        }
        dsdiff_ctx->track_is_open = false;

        /* Write per-track ID3 tag if enabled */
        if (result == DSDPIPE_OK && dsdiff_ctx->id3_version) {
            /* Override track numbering for edit master mode
             * Selection "1,2,3,5" becomes sequential "1/4, 2/4, 3/4, 4/4"
             * tracks_written is 0-indexed at this point (before increment) */
            uint8_t sequential_track = (uint8_t)(dsdiff_ctx->tracks_written + 1);
            dsdiff_ctx->track_metadata.track_number = sequential_track;
            if (dsdiff_ctx->track_selection_count > 0) {
                dsdiff_ctx->track_metadata.track_total = dsdiff_ctx->track_selection_count;
            }

            /* The cover of the file is that of its tracks too */
            if (dsdiff_ctx->have_album_metadata &&
                dsdpipe_picture_equal(&dsdiff_ctx->track_metadata.picture,
                                      &dsdiff_ctx->album_metadata.picture)) {
                dsdpipe_metadata_set_picture(&dsdiff_ctx->track_metadata, NULL, NULL, 0);
            }

            /* track_metadata contains both album and track info */
            result = set_id3_tag(dsdiff_ctx->dsdiff_handle,
                                 (uint32_t)dsdiff_ctx->tracks_written,
                                 &dsdiff_ctx->track_metadata, sequential_track,
                                 dsdiff_ctx->id3_version);
        }
    } else {
        /* Per-track mode: finalize and close file */
        result = close_file(dsdiff_ctx);
    }

    if (result == DSDPIPE_OK) {
        dsdiff_ctx->tracks_written++;
    }
    return result;
}

static int dsdiff_sink_write_frame(void *ctx, const dsdpipe_buffer_t *buffer)
{
    dsdpipe_sink_dsdiff_ctx_t *dsdiff_ctx = (dsdpipe_sink_dsdiff_ctx_t *)ctx;
    int result;

    if (!dsdiff_ctx || !buffer) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    if (!dsdiff_ctx->dsdiff_handle) {
        return DSDPIPE_ERROR_NOT_CONFIGURED;
    }

    if (!dsdiff_ctx->edit_master && !dsdiff_ctx->track_is_open) {
        return DSDPIPE_ERROR_NOT_CONFIGURED;
    }

    /* Write audio data based on format */
    if (buffer->format.type == DSDPIPE_FORMAT_DST && dsdiff_ctx->write_dst) {
        /* Write DST frame directly (passthrough) */
        result = dsdiff_write_dst_frame(dsdiff_ctx->dsdiff_handle,
                                        buffer->data,
                                        (uint32_t)buffer->size);
        if (result != DSDIFF_SUCCESS) {
            return DSDPIPE_ERROR_WRITE;
        }

        dsdiff_ctx->current_sample += dsdiff_ctx->format.sample_rate /
                                      dsdiff_ctx->format.frame_rate;
    } else {
        /* Write DSD data */
        uint32_t written = 0;
        result = dsdiff_write_dsd_data(dsdiff_ctx->dsdiff_handle,
                                       buffer->data,
                                       (uint32_t)buffer->size,
                                       &written);
        if (result != DSDIFF_SUCCESS) {
            return DSDPIPE_ERROR_WRITE;
        }

        /* Update sample counter: 8 samples per byte per channel */
        dsdiff_ctx->current_sample += (uint64_t)(buffer->size * 8) / dsdiff_ctx->format.channel_count;
        dsdiff_ctx->bytes_written += written;
    }

    dsdiff_ctx->frames_written++;

    return DSDPIPE_OK;
}

static int dsdiff_sink_finalize(void *ctx)
{
    dsdpipe_sink_dsdiff_ctx_t *dsdiff_ctx = (dsdpipe_sink_dsdiff_ctx_t *)ctx;

    if (!dsdiff_ctx) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    return close_file(dsdiff_ctx);
}

static uint32_t dsdiff_sink_get_capabilities(void *ctx)
{
    dsdpipe_sink_dsdiff_ctx_t *dsdiff_ctx = (dsdpipe_sink_dsdiff_ctx_t *)ctx;
    uint32_t caps = DSDPIPE_SINK_CAP_DSD | DSDPIPE_SINK_CAP_METADATA;

    if (dsdiff_ctx && dsdiff_ctx->write_dst) {
        caps |= DSDPIPE_SINK_CAP_DST;
    }
    if (dsdiff_ctx && dsdiff_ctx->edit_master) {
        caps |= DSDPIPE_SINK_CAP_MARKERS | DSDPIPE_SINK_CAP_MULTI_TRACK;
    }

    return caps;
}

static void dsdiff_sink_destroy(void *ctx)
{
    dsdpipe_sink_dsdiff_ctx_t *dsdiff_ctx = (dsdpipe_sink_dsdiff_ctx_t *)ctx;

    if (!dsdiff_ctx) {
        return;
    }

    dsdiff_sink_close(ctx);
    sa_free(dsdiff_ctx);
}

/*============================================================================
 * Operations Table
 *============================================================================*/

static const dsdpipe_sink_ops_t s_dsdiff_sink_ops = {
    .open = dsdiff_sink_open,
    .close = dsdiff_sink_close,
    .track_start = dsdiff_sink_track_start,
    .track_end = dsdiff_sink_track_end,
    .write_frame = dsdiff_sink_write_frame,
    .finalize = dsdiff_sink_finalize,
    .get_capabilities = dsdiff_sink_get_capabilities,
    .destroy = dsdiff_sink_destroy
};

/*============================================================================
 * Factory Function
 *============================================================================*/

int dsdpipe_sink_dsdiff_create(dsdpipe_sink_t **sink,
                                const dsdpipe_sink_config_t *config)
{
    dsdpipe_sink_t *new_sink;
    dsdpipe_sink_dsdiff_ctx_t *ctx;

    if (!sink || !config) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    new_sink = (dsdpipe_sink_t *)sa_calloc(1, sizeof(*new_sink));
    if (!new_sink) {
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }

    ctx = (dsdpipe_sink_dsdiff_ctx_t *)sa_calloc(1, sizeof(*ctx));
    if (!ctx) {
        sa_free(new_sink);
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }

    /* Store configuration */
    ctx->write_dst = config->opts.dsdiff.write_dst;
    ctx->edit_master = config->opts.dsdiff.edit_master;
    ctx->id3_version = config->opts.dsdiff.id3_version;
    ctx->track_filename_format = config->track_filename_format;

    /* Initialize metadata structures */
    dsdpipe_metadata_init(&ctx->album_metadata);
    dsdpipe_metadata_init(&ctx->track_metadata);

    new_sink->type = config->opts.dsdiff.edit_master
                     ? DSDPIPE_SINK_DSDIFF_EDIT : DSDPIPE_SINK_DSDIFF;
    new_sink->ops = &s_dsdiff_sink_ops;
    new_sink->ctx = ctx;
    new_sink->config = *config;
    new_sink->config.path = dsdpipe_strdup(config->path);
    new_sink->is_open = false;
    if (!new_sink->config.path) {
        sa_free(ctx);
        sa_free(new_sink);
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }

    *sink = new_sink;
    return DSDPIPE_OK;
}

void dsdpipe_sink_dsdiff_set_track_count(void *ctx, uint8_t track_count)
{
    dsdpipe_sink_dsdiff_ctx_t *dsdiff_ctx = (dsdpipe_sink_dsdiff_ctx_t *)ctx;
    if (dsdiff_ctx) {
        dsdiff_ctx->track_selection_count = track_count;
    }
}
