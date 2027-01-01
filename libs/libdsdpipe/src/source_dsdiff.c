/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief DSDIFF source implementation for libdsdpipe
 * DSDIFF files can contain either DSD or DST compressed data.
 * Edit Master files have markers that define track boundaries.
 * Non-edit-master files are treated as single-track files.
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
#include "id3_parser.h"

#include <libdsdiff/dsdiff.h>
#include <libsautil/mem.h>

#include <string.h>

/*============================================================================
 * Constants
 *============================================================================*/

/** Frame rate for SACD-compatible output (frames per second) */
#define DSDIFF_SOURCE_FRAME_RATE    75

/** Maximum metadata string buffer size */
#define DSDIFF_MAX_STRING_SIZE      1024

/** Maximum number of tracks from markers */
#define DSDIFF_MAX_TRACKS           255

/*============================================================================
 * Track Info Structure
 *============================================================================*/

/**
 * @brief Track boundary information from markers
 *
 * Positions are multiples of samples_per_unit, so that adjacent tracks neither
 * share nor lose audio.
 */
typedef struct dsdiff_track_info_s {
    uint64_t start_sample;      /**< Start sample offset */
    uint64_t end_sample;        /**< End sample offset (exclusive) */
    char *title;                /**< Track title from marker text (may be NULL) */
} dsdiff_track_info_t;

/**
 * @brief A DST frame as it is in the file
 */
typedef struct dst_frame_s {
    uint8_t *data;
    uint32_t size;
    uint64_t end;                       /**< Number of the frame behind this one, 0 if unused */
} dst_frame_t;

/** The frames on both sides of the end of a track are read again for the next track */
#define DSDIFF_SOURCE_RECENT_FRAMES 2

/*============================================================================
 * DSDIFF Source Context
 *============================================================================*/

typedef struct dsdpipe_source_dsdiff_ctx_s {
    /* libdsdiff handle */
    dsdiff_t *dsdiff;                   /**< DSDIFF file handle */

    /* Cached format info */
    dsdpipe_format_t format;           /**< Audio format */
    uint64_t total_samples;             /**< Total samples in file */
    uint32_t samples_per_frame;         /**< Samples per channel in one frame */
    uint32_t samples_per_unit;          /**< Smallest seekable step: a byte or a DST frame */

    /* Track info */
    uint8_t track_count;                /**< Number of tracks */
    dsdiff_track_info_t *tracks;        /**< Track info array */

    /* Playback state */
    uint8_t current_track;              /**< Current track (1-based) */
    uint64_t track_end_sample;          /**< End sample of current track */
    uint64_t current_sample;            /**< Current sample position */
    uint64_t dst_position;              /**< Frame the next sequential DST read returns */
    dst_frame_t recent[DSDIFF_SOURCE_RECENT_FRAMES]; /**< Last DST frames that were read */

    /* State flags */
    bool is_open;                       /**< Whether source is open */
    bool keep_pauses;                   /**< Whether a track includes the pause after it */
} dsdpipe_source_dsdiff_ctx_t;

/*============================================================================
 * Helper Functions
 *============================================================================*/

/**
 * @brief Position of a marker, limited to the audio in the file
 */
static uint64_t marker_position(const dsdpipe_source_dsdiff_ctx_t *ctx,
                                const dsdiff_marker_t *marker)
{
    int64_t seconds = (int64_t)marker->time.hours * 3600 +
                      (int64_t)marker->time.minutes * 60 + marker->time.seconds;
    int64_t position = seconds * ctx->format.sample_rate + marker->time.samples +
                       marker->offset;

    if (position < 0) {
        return 0;
    }
    if ((uint64_t)position > ctx->total_samples) {
        return ctx->total_samples;
    }
    return (uint64_t)position;
}

/**
 * @brief End the tracks that contain a position at that position
 */
static void end_tracks_at(dsdpipe_source_dsdiff_ctx_t *ctx, uint64_t position)
{
    for (int i = 0; i < ctx->track_count; i++) {
        dsdiff_track_info_t *track = &ctx->tracks[i];
        if (position > track->start_sample && position < track->end_sample) {
            track->end_sample = position;
        }
    }
}

/**
 * @brief Move the track boundaries to positions the file can be split at
 *
 * Starts are rounded down. Ends are rounded up, except where another track
 * starts within the rounded part.
 */
static void align_tracks(dsdpipe_source_dsdiff_ctx_t *ctx)
{
    const uint64_t unit = ctx->samples_per_unit;

    for (int i = 0; i < ctx->track_count; i++) {
        uint64_t end = ctx->tracks[i].end_sample;
        uint64_t aligned = (end + unit - 1) / unit * unit;

        for (int t = 0; t < ctx->track_count; t++) {
            uint64_t start = ctx->tracks[t].start_sample;
            if (start >= end && start < aligned) {
                aligned = end / unit * unit;
            }
        }
        ctx->tracks[i].end_sample = aligned;
    }

    for (int i = 0; i < ctx->track_count; i++) {
        ctx->tracks[i].start_sample = ctx->tracks[i].start_sample / unit * unit;
    }
}

/**
 * @brief Build the track list
 *
 * Every TRACK_START marker begins a track, which ends at the next TRACK_STOP or
 * TRACK_START, or at the end of the audio. A file without TRACK_START markers
 * is one track.
 */
static int parse_tracks_from_markers(dsdpipe_source_dsdiff_ctx_t *ctx)
{
    int marker_count = 0;

    ctx->track_count = 0;
    ctx->tracks = (dsdiff_track_info_t *)sa_calloc(DSDIFF_MAX_TRACKS, sizeof(*ctx->tracks));
    if (!ctx->tracks) {
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }

    if (dsdiff_get_dsd_marker_count(ctx->dsdiff, &marker_count) != DSDIFF_SUCCESS) {
        marker_count = 0;
    }

    for (int i = 0; i < marker_count && ctx->track_count < DSDIFF_MAX_TRACKS; i++) {
        dsdiff_marker_t marker;
        memset(&marker, 0, sizeof(marker));

        if (dsdiff_get_dsd_marker(ctx->dsdiff, i, &marker) != DSDIFF_SUCCESS) {
            return DSDPIPE_ERROR_OUT_OF_MEMORY;
        }

        if (marker.mark_type == DSDIFF_MARK_TRACK_START) {
            dsdiff_track_info_t *track = &ctx->tracks[ctx->track_count++];
            track->start_sample = marker_position(ctx, &marker);
            track->end_sample = ctx->total_samples;
            if (marker.text_length > 0) {
                track->title = marker.marker_text;
                marker.marker_text = NULL;
            }
        }
        sa_free(marker.marker_text);
    }

    if (ctx->track_count == 0) {
        ctx->track_count = 1;
        ctx->tracks[0].end_sample = ctx->total_samples;
        return DSDPIPE_OK;
    }

    for (int i = 0; i < ctx->track_count; i++) {
        end_tracks_at(ctx, ctx->tracks[i].start_sample);
    }

    for (int i = 0; i < marker_count; i++) {
        dsdiff_marker_t marker;
        memset(&marker, 0, sizeof(marker));

        if (dsdiff_get_dsd_marker(ctx->dsdiff, i, &marker) != DSDIFF_SUCCESS) {
            return DSDPIPE_ERROR_OUT_OF_MEMORY;
        }
        if (marker.mark_type == DSDIFF_MARK_TRACK_STOP) {
            end_tracks_at(ctx, marker_position(ctx, &marker));
        }
        sa_free(marker.marker_text);
    }

    align_tracks(ctx);
    return DSDPIPE_OK;
}

/**
 * @brief End of a track as it is read, with the pause after it if that is kept
 */
static uint64_t get_track_end(const dsdpipe_source_dsdiff_ctx_t *ctx, uint8_t track_number)
{
    uint64_t end = ctx->tracks[track_number - 1].end_sample;

    if (ctx->keep_pauses && track_number < ctx->track_count &&
        ctx->tracks[track_number].start_sample > end) {
        end = ctx->tracks[track_number].start_sample;
    }
    return end;
}

/**
 * @brief Free track info array
 */
static void free_tracks(dsdpipe_source_dsdiff_ctx_t *ctx)
{
    if (ctx->tracks) {
        for (int i = 0; i < ctx->track_count; i++) {
            sa_free(ctx->tracks[i].title);
        }
        sa_free(ctx->tracks);
        ctx->tracks = NULL;
    }
    ctx->track_count = 0;
}

/*============================================================================
 * Source Operations
 *============================================================================*/

/**
 * @brief Read the audio format and length of the opened file
 */
static int read_file_info(dsdpipe_source_dsdiff_ctx_t *ctx)
{
    dsdiff_audio_type_t audio_type;
    uint16_t channel_count;
    uint32_t sample_rate;

    if (dsdiff_get_audio_type(ctx->dsdiff, &audio_type) != DSDIFF_SUCCESS ||
        dsdiff_get_channel_count(ctx->dsdiff, &channel_count) != DSDIFF_SUCCESS ||
        dsdiff_get_sample_rate(ctx->dsdiff, &sample_rate) != DSDIFF_SUCCESS) {
        return DSDPIPE_ERROR_SOURCE_OPEN;
    }

    ctx->format.type = (audio_type == DSDIFF_AUDIO_DST) ? DSDPIPE_FORMAT_DST
                                                        : DSDPIPE_FORMAT_DSD_RAW;
    ctx->format.sample_rate = sample_rate;
    ctx->format.channel_count = channel_count;
    ctx->format.bits_per_sample = 1;
    ctx->format.frame_rate = DSDIFF_SOURCE_FRAME_RATE;

    ctx->samples_per_frame = sample_rate / DSDIFF_SOURCE_FRAME_RATE;
    if (ctx->samples_per_frame == 0) {
        return DSDPIPE_ERROR_UNSUPPORTED;
    }

    if (audio_type == DSDIFF_AUDIO_DST) {
        uint32_t dst_frame_count = 0;
        if (dsdiff_get_dst_frame_count(ctx->dsdiff, &dst_frame_count) != DSDIFF_SUCCESS ||
            dst_frame_count == 0) {
            return DSDPIPE_ERROR_SOURCE_OPEN;
        }
        ctx->samples_per_unit = ctx->samples_per_frame;
        ctx->total_samples = (uint64_t)dst_frame_count * ctx->samples_per_frame;
    } else {
        /* libdsdiff counts in bytes per channel */
        uint64_t byte_count = 0;
        if (dsdiff_get_sample_frame_count(ctx->dsdiff, &byte_count) != DSDIFF_SUCCESS) {
            return DSDPIPE_ERROR_SOURCE_OPEN;
        }
        ctx->samples_per_unit = 8;
        ctx->total_samples = byte_count * 8;
    }

    return DSDPIPE_OK;
}

static void dsdiff_source_close(void *ctx)
{
    dsdpipe_source_dsdiff_ctx_t *dsdiff_ctx = (dsdpipe_source_dsdiff_ctx_t *)ctx;

    if (!dsdiff_ctx) {
        return;
    }

    free_tracks(dsdiff_ctx);
    for (int i = 0; i < DSDIFF_SOURCE_RECENT_FRAMES; i++) {
        sa_freep(&dsdiff_ctx->recent[i].data);
        dsdiff_ctx->recent[i].end = 0;
    }

    if (dsdiff_ctx->dsdiff) {
        dsdiff_close(dsdiff_ctx->dsdiff);
        dsdiff_ctx->dsdiff = NULL;
    }

    dsdiff_ctx->is_open = false;
}

static int dsdiff_source_open(void *ctx, const char *path)
{
    dsdpipe_source_dsdiff_ctx_t *dsdiff_ctx = (dsdpipe_source_dsdiff_ctx_t *)ctx;
    int result;

    if (!dsdiff_ctx || !path) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    result = dsdiff_new(&dsdiff_ctx->dsdiff);
    if (result != DSDIFF_SUCCESS) {
        dsdiff_ctx->dsdiff = NULL;
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }

    result = dsdiff_open(dsdiff_ctx->dsdiff, path);
    if (result != DSDIFF_SUCCESS) {
        dsdiff_close(dsdiff_ctx->dsdiff);
        dsdiff_ctx->dsdiff = NULL;
        return DSDPIPE_ERROR_SOURCE_OPEN;
    }

    result = read_file_info(dsdiff_ctx);
    if (result == DSDPIPE_OK) {
        result = parse_tracks_from_markers(dsdiff_ctx);
    }
    if (result != DSDPIPE_OK) {
        dsdiff_source_close(dsdiff_ctx);
        return result;
    }

    dsdiff_ctx->current_track = 0;
    dsdiff_ctx->current_sample = 0;
    dsdiff_ctx->dst_position = 0;
    dsdiff_ctx->is_open = true;

    return DSDPIPE_OK;
}

static int dsdiff_source_get_track_count(void *ctx, uint8_t *count)
{
    dsdpipe_source_dsdiff_ctx_t *dsdiff_ctx = (dsdpipe_source_dsdiff_ctx_t *)ctx;

    if (!dsdiff_ctx || !count) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    if (!dsdiff_ctx->is_open) {
        return DSDPIPE_ERROR_NOT_CONFIGURED;
    }

    *count = dsdiff_ctx->track_count;
    return DSDPIPE_OK;
}

static int dsdiff_source_get_format(void *ctx, dsdpipe_format_t *format)
{
    dsdpipe_source_dsdiff_ctx_t *dsdiff_ctx = (dsdpipe_source_dsdiff_ctx_t *)ctx;

    if (!dsdiff_ctx || !format) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    if (!dsdiff_ctx->is_open) {
        return DSDPIPE_ERROR_NOT_CONFIGURED;
    }

    *format = dsdiff_ctx->format;
    return DSDPIPE_OK;
}

/**
 * @brief Make the given DST frame the next one to be read
 *
 * DST frames vary in size. Without an index the only way to a frame is reading
 * the ones in front of it.
 */
static int seek_dst_frame(dsdpipe_source_dsdiff_ctx_t *ctx, uint64_t frame_index)
{
    int has_index = 0;

    if (ctx->dst_position == frame_index) {
        return DSDPIPE_OK;
    }

    if (dsdiff_has_dst_index(ctx->dsdiff, &has_index) == DSDIFF_SUCCESS && has_index &&
        dsdiff_seek_dst_frame(ctx->dsdiff, (uint32_t)frame_index) == DSDIFF_SUCCESS) {
        ctx->dst_position = frame_index;
        return DSDPIPE_OK;
    }

    if (ctx->dst_position > frame_index) {
        if (dsdiff_seek_dsd_start(ctx->dsdiff) != DSDIFF_SUCCESS) {
            return DSDPIPE_ERROR_READ;
        }
        ctx->dst_position = 0;
    }

    size_t capacity = dsdpipe_dst_frame_capacity(&ctx->format);
    uint8_t *skipped = (uint8_t *)sa_malloc(capacity);
    if (!skipped) {
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }

    int result = DSDPIPE_OK;
    while (ctx->dst_position < frame_index) {
        uint32_t frame_size = 0;
        if (dsdiff_read_dst_frame(ctx->dsdiff, skipped, (uint32_t)capacity,
                                  &frame_size) != DSDIFF_SUCCESS) {
            result = DSDPIPE_ERROR_READ;
            break;
        }
        ctx->dst_position++;
    }

    sa_free(skipped);
    return result;
}

/**
 * @brief Read any DST frame
 *
 * The last ones come from memory, because going back in a file without an
 * index means reading it from the start.
 */
static int read_dst_frame(dsdpipe_source_dsdiff_ctx_t *ctx, uint64_t frame_index,
                          dsdpipe_buffer_t *buffer)
{
    dst_frame_t *recent = &ctx->recent[frame_index % DSDIFF_SOURCE_RECENT_FRAMES];

    if (recent->end != frame_index + 1) {
        int result = seek_dst_frame(ctx, frame_index);
        if (result != DSDPIPE_OK) {
            return result;
        }

        const size_t capacity = dsdpipe_dst_frame_capacity(&ctx->format);
        if (!recent->data) {
            recent->data = (uint8_t *)sa_malloc(capacity);
            if (!recent->data) {
                return DSDPIPE_ERROR_OUT_OF_MEMORY;
            }
        }
        recent->end = 0;
        if (dsdiff_read_dst_frame(ctx->dsdiff, recent->data, (uint32_t)capacity,
                                  &recent->size) != DSDIFF_SUCCESS) {
            return DSDPIPE_ERROR_READ;
        }
        recent->end = frame_index + 1;
        ctx->dst_position++;
    }

    if (recent->size > buffer->capacity) {
        return DSDPIPE_ERROR_INTERNAL;
    }
    memcpy(buffer->data, recent->data, recent->size);
    buffer->size = recent->size;
    return DSDPIPE_OK;
}

static int seek_dsd_sample(dsdpipe_source_dsdiff_ctx_t *ctx, uint64_t sample)
{
    return dsdiff_seek_dsd_data(ctx->dsdiff, (int64_t)(sample / 8), DSDIFF_SEEK_SET) ==
                   DSDIFF_SUCCESS
               ? DSDPIPE_OK : DSDPIPE_ERROR_READ;
}

static int read_dsd_bytes(dsdpipe_source_dsdiff_ctx_t *ctx, uint8_t *data, size_t size)
{
    uint32_t bytes_read = 0;
    int result = dsdiff_read_dsd_data(ctx->dsdiff, data, (uint32_t)size, &bytes_read);

    return result == DSDIFF_SUCCESS && bytes_read == size ? DSDPIPE_OK : DSDPIPE_ERROR_READ;
}

static int dsdiff_source_seek_track(void *ctx, uint8_t track_number)
{
    dsdpipe_source_dsdiff_ctx_t *dsdiff_ctx = (dsdpipe_source_dsdiff_ctx_t *)ctx;

    if (!dsdiff_ctx) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    if (!dsdiff_ctx->is_open) {
        return DSDPIPE_ERROR_NOT_CONFIGURED;
    }

    if (track_number == 0 || track_number > dsdiff_ctx->track_count) {
        return DSDPIPE_ERROR_TRACK_NOT_FOUND;
    }

    const dsdiff_track_info_t *track = &dsdiff_ctx->tracks[track_number - 1];
    uint64_t end_sample = get_track_end(dsdiff_ctx, track_number);

    if (track->start_sample < end_sample && dsdiff_ctx->format.type != DSDPIPE_FORMAT_DST) {
        int result = seek_dsd_sample(dsdiff_ctx, track->start_sample);
        if (result != DSDPIPE_OK) {
            return result;
        }
    }

    dsdiff_ctx->current_track = track_number;
    dsdiff_ctx->current_sample = track->start_sample;
    dsdiff_ctx->track_end_sample = end_sample;

    return DSDPIPE_OK;
}

static int dsdiff_source_seek_frame(void *ctx, uint64_t frame)
{
    dsdpipe_source_dsdiff_ctx_t *dsdiff_ctx = (dsdpipe_source_dsdiff_ctx_t *)ctx;
    const uint64_t start = dsdiff_ctx->tracks[dsdiff_ctx->current_track - 1].start_sample;
    const uint64_t length = dsdiff_ctx->track_end_sample - start;
    const uint64_t spf = dsdiff_ctx->samples_per_frame;

    if (frame > (length + spf - 1) / spf) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    const uint64_t offset = frame * spf < length ? frame * spf : length;
    if (dsdiff_ctx->format.type != DSDPIPE_FORMAT_DST) {
        int result = seek_dsd_sample(dsdiff_ctx, start + offset);
        if (result != DSDPIPE_OK) {
            return result;
        }
    }
    dsdiff_ctx->current_sample = start + offset;
    return DSDPIPE_OK;
}

static int dsdiff_source_read_frame(void *ctx, dsdpipe_buffer_t *buffer)
{
    dsdpipe_source_dsdiff_ctx_t *dsdiff_ctx = (dsdpipe_source_dsdiff_ctx_t *)ctx;
    int result;

    if (!dsdiff_ctx || !buffer) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    if (!dsdiff_ctx->is_open) {
        return DSDPIPE_ERROR_NOT_CONFIGURED;
    }

    if (dsdiff_ctx->current_track == 0) {
        return DSDPIPE_ERROR_TRACK_NOT_FOUND;
    }

    if (dsdiff_ctx->current_sample >= dsdiff_ctx->track_end_sample) {
        return DSDPIPE_END_OF_TRACK;
    }

    if (dsdiff_ctx->format.type == DSDPIPE_FORMAT_DST) {
        result = read_dst_frame(dsdiff_ctx,
                                dsdiff_ctx->current_sample / dsdiff_ctx->samples_per_frame,
                                buffer);
        if (result != DSDPIPE_OK) {
            return result;
        }
        dsdiff_ctx->current_sample += dsdiff_ctx->samples_per_frame;
    } else {
        uint64_t samples = dsdiff_ctx->track_end_sample - dsdiff_ctx->current_sample;
        if (samples > dsdiff_ctx->samples_per_frame) {
            samples = dsdiff_ctx->samples_per_frame;
        }

        size_t byte_count = (size_t)(samples / 8) * dsdiff_ctx->format.channel_count;
        if (byte_count > buffer->capacity) {
            return DSDPIPE_ERROR_INTERNAL;
        }

        result = read_dsd_bytes(dsdiff_ctx, buffer->data, byte_count);
        if (result != DSDPIPE_OK) {
            return result;
        }
        buffer->size = byte_count;
        dsdiff_ctx->current_sample += samples;
    }

    buffer->format = dsdiff_ctx->format;
    return DSDPIPE_OK;
}

/**
 * @brief Read the frame from a sample on, with silence outside the audio of the file
 */
static int read_dsd_around(dsdpipe_source_dsdiff_ctx_t *ctx, int64_t first_sample,
                           dsdpipe_buffer_t *buffer)
{
    const int64_t total = (int64_t)ctx->total_samples;
    const size_t channels = ctx->format.channel_count;
    int64_t end = first_sample + ctx->samples_per_frame;
    int64_t start = first_sample < 0 ? 0 : first_sample;

    if (end > total) {
        end = total;
    }
    if (start >= end) {
        return DSDPIPE_OK;
    }

    memset(buffer->data, DSDPIPE_DSD_SILENCE, ctx->samples_per_frame / 8 * channels);
    int result = seek_dsd_sample(ctx, (uint64_t)start);
    if (result == DSDPIPE_OK) {
        result = read_dsd_bytes(ctx, buffer->data + (size_t)(start - first_sample) / 8 * channels,
                                (size_t)(end - start) / 8 * channels);
    }
    if (result == DSDPIPE_OK) {
        buffer->size = ctx->samples_per_frame / 8 * channels;
    }
    return result;
}

static int dsdiff_source_read_outside(void *ctx, dsdpipe_frame_role_t role,
                                      dsdpipe_buffer_t *buffer)
{
    dsdpipe_source_dsdiff_ctx_t *dsdiff_ctx = (dsdpipe_source_dsdiff_ctx_t *)ctx;
    const uint32_t frame = dsdiff_ctx->samples_per_frame;
    const uint64_t position = dsdiff_ctx->current_sample;
    int result = DSDPIPE_OK;

    if (dsdiff_ctx->format.type != DSDPIPE_FORMAT_DST) {
        const int64_t first = (int64_t)position - (role == DSDPIPE_FRAME_BEFORE ? frame : 0);
        result = read_dsd_around(dsdiff_ctx, first, buffer);
    } else if (role == DSDPIPE_FRAME_BEFORE && position >= frame) {
        result = read_dst_frame(dsdiff_ctx, position / frame - 1, buffer);
    } else if (role == DSDPIPE_FRAME_AFTER && position < dsdiff_ctx->total_samples) {
        result = read_dst_frame(dsdiff_ctx, position / frame, buffer);
    }

    /* The track does not depend on audio that is not in it */
    if (result == DSDPIPE_ERROR_READ) {
        buffer->size = 0;
        result = DSDPIPE_OK;
    }
    if (result == DSDPIPE_OK && role == DSDPIPE_FRAME_BEFORE &&
        dsdiff_ctx->format.type != DSDPIPE_FORMAT_DST) {
        result = seek_dsd_sample(dsdiff_ctx, position);
    }
    return result;
}

static int dsdiff_source_get_album_metadata(void *ctx, dsdpipe_metadata_t *metadata)
{
    dsdpipe_source_dsdiff_ctx_t *dsdiff_ctx = (dsdpipe_source_dsdiff_ctx_t *)ctx;
    char buffer[DSDIFF_MAX_STRING_SIZE];
    uint32_t length;
    int has_field;
    int result;

    if (!dsdiff_ctx || !metadata) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    if (!dsdiff_ctx->is_open || !dsdiff_ctx->dsdiff) {
        return DSDPIPE_ERROR_NOT_CONFIGURED;
    }

    int copied = DSDPIPE_OK;

    /* Initialize metadata structure */
    dsdpipe_metadata_init(metadata);

    /* Set basic info */
    metadata->track_total = dsdiff_ctx->track_count;
    metadata->disc_number = 1;
    metadata->disc_total = 1;

    /* Parse ID3 tag first (if present) - DIIN native metadata will override */
    uint8_t *id3_data = NULL;
    uint32_t id3_size = 0;
    result = dsdiff_get_id3_tag(dsdiff_ctx->dsdiff, &id3_data, &id3_size);
    if (result == DSDIFF_SUCCESS && id3_data && id3_size > 0) {
        /* id3_data points to internal memory, do not free */
        if (id3_parse_to_metadata(id3_data, (size_t)id3_size, metadata) == ID3_PARSE_ERROR_MEMORY) {
            return DSDPIPE_ERROR_OUT_OF_MEMORY;
        }
    }

    /* DIIN native metadata takes priority over ID3 */

    /* Disc title (overwrites ID3 album title if present) */
    result = dsdiff_has_disc_title(dsdiff_ctx->dsdiff, &has_field);
    if (result == DSDIFF_SUCCESS && has_field) {
        length = sizeof(buffer);
        result = dsdiff_get_disc_title(dsdiff_ctx->dsdiff, &length, buffer);
        if (result == DSDIFF_SUCCESS && length > 0) {
            buffer[length < sizeof(buffer) ? length : sizeof(buffer) - 1] = '\0';
            dsdpipe_copy_string(&copied, &metadata->album_title, buffer);
            /* Also store in tags as "DITI" (DSDIFF Disc Title) */
            dsdpipe_keep_error(&copied, dsdpipe_metadata_set_tag(metadata, "DITI", buffer));
        }
    }

    /* Disc artist (overwrites ID3 album artist if present) */
    result = dsdiff_has_disc_artist(dsdiff_ctx->dsdiff, &has_field);
    if (result == DSDIFF_SUCCESS && has_field) {
        length = sizeof(buffer);
        result = dsdiff_get_disc_artist(dsdiff_ctx->dsdiff, &length, buffer);
        if (result == DSDIFF_SUCCESS && length > 0) {
            buffer[length < sizeof(buffer) ? length : sizeof(buffer) - 1] = '\0';
            dsdpipe_copy_string(&copied, &metadata->album_artist, buffer);
            /* Also store in tags as "DIAR" (DSDIFF Disc Artist) */
            dsdpipe_keep_error(&copied, dsdpipe_metadata_set_tag(metadata, "DIAR", buffer));
        }
    }

    return copied;
}

static int dsdiff_source_get_track_metadata(void *ctx, uint8_t track_number,
                                            dsdpipe_metadata_t *metadata)
{
    dsdpipe_source_dsdiff_ctx_t *dsdiff_ctx = (dsdpipe_source_dsdiff_ctx_t *)ctx;
    int result;
    int copied = DSDPIPE_OK;

    if (!dsdiff_ctx || !metadata) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    if (!dsdiff_ctx->is_open || !dsdiff_ctx->dsdiff) {
        return DSDPIPE_ERROR_NOT_CONFIGURED;
    }

    if (track_number == 0 || track_number > dsdiff_ctx->track_count) {
        return DSDPIPE_ERROR_TRACK_NOT_FOUND;
    }

    /* Start with album metadata */
    result = dsdiff_source_get_album_metadata(ctx, metadata);
    if (result != DSDPIPE_OK) {
        return result;
    }

    /* Get track info */
    dsdiff_track_info_t *track = &dsdiff_ctx->tracks[track_number - 1];

    /* Track title from marker text (as fallback) */
    if (track->title) {
        dsdpipe_copy_string(&copied, &metadata->track_title, track->title);
    }

    /* Read per-track ID3 tag if present (Edit Master mode)
     * Per-track ID3 overrides marker-based fields */
    uint8_t *track_id3_data = NULL;
    uint32_t track_id3_size = 0;
    uint32_t track_index = (uint32_t)(track_number - 1);  /* 0-based index */

    result = dsdiff_get_track_id3_tag(dsdiff_ctx->dsdiff, track_index,
                                       &track_id3_data, &track_id3_size);
    if (result == DSDIFF_SUCCESS && track_id3_data && track_id3_size > 0) {
        /* Parse per-track ID3 directly into metadata.
         * id3_parse_to_metadata() only overwrites fields present in the tag,
         * so album-level fields and marker-derived title remain unless
         * the per-track ID3 has those frames. */
        if (id3_parse_to_metadata(track_id3_data, (size_t)track_id3_size,
                                  metadata) == ID3_PARSE_ERROR_MEMORY) {
            copied = DSDPIPE_ERROR_OUT_OF_MEMORY;
        }

        /* Free the allocated ID3 data (dsdiff_get_track_id3_tag allocates) */
        sa_free(track_id3_data);
    } else if (result == DSDIFF_ERROR_OUT_OF_MEMORY) {
        copied = DSDPIPE_ERROR_OUT_OF_MEMORY;
    }

    /* The tags of the tracks in one file can have equal numbers, and file names are made from
     * them. A file with one track can be any track of an album. */
    if (dsdiff_ctx->track_count > 1 || metadata->track_number == 0) {
        metadata->track_number = track_number;
        metadata->track_total = dsdiff_ctx->track_count;
    }

    uint64_t end_sample = get_track_end(dsdiff_ctx, track_number);
    uint64_t sample_count = end_sample - track->start_sample;
    metadata->duration_seconds = (double)sample_count / (double)dsdiff_ctx->format.sample_rate;
    metadata->pause_seconds = (double)(end_sample - track->end_sample) /
                              (double)dsdiff_ctx->format.sample_rate;
    metadata->duration_frames = (uint32_t)(sample_count / dsdiff_ctx->samples_per_frame);
    metadata->start_frame = (uint32_t)(track->start_sample / dsdiff_ctx->samples_per_frame);

    return copied;
}

static int dsdiff_source_get_track_frames(void *ctx, uint8_t track_number,
                                          uint64_t *frames)
{
    dsdpipe_source_dsdiff_ctx_t *dsdiff_ctx = (dsdpipe_source_dsdiff_ctx_t *)ctx;

    if (!dsdiff_ctx || !frames) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    if (!dsdiff_ctx->is_open) {
        return DSDPIPE_ERROR_NOT_CONFIGURED;
    }

    if (track_number == 0 || track_number > dsdiff_ctx->track_count) {
        return DSDPIPE_ERROR_TRACK_NOT_FOUND;
    }

    const dsdiff_track_info_t *track = &dsdiff_ctx->tracks[track_number - 1];
    uint64_t sample_count = get_track_end(dsdiff_ctx, track_number) - track->start_sample;
    *frames = (sample_count + dsdiff_ctx->samples_per_frame - 1) / dsdiff_ctx->samples_per_frame;

    return DSDPIPE_OK;
}

static void dsdiff_source_set_keep_pauses(void *ctx, bool keep_pauses)
{
    ((dsdpipe_source_dsdiff_ctx_t *)ctx)->keep_pauses = keep_pauses;
}

static void dsdiff_source_destroy(void *ctx)
{
    dsdpipe_source_dsdiff_ctx_t *dsdiff_ctx = (dsdpipe_source_dsdiff_ctx_t *)ctx;

    if (!dsdiff_ctx) {
        return;
    }

    dsdiff_source_close(ctx);
    sa_free(dsdiff_ctx);
}

/*============================================================================
 * Operations Table
 *============================================================================*/

static const dsdpipe_source_ops_t s_dsdiff_source_ops = {
    .open = dsdiff_source_open,
    .close = dsdiff_source_close,
    .get_track_count = dsdiff_source_get_track_count,
    .get_format = dsdiff_source_get_format,
    .seek_track = dsdiff_source_seek_track,
    .seek_frame = dsdiff_source_seek_frame,
    .read_frame = dsdiff_source_read_frame,
    .read_outside = dsdiff_source_read_outside,
    .get_album_metadata = dsdiff_source_get_album_metadata,
    .get_track_metadata = dsdiff_source_get_track_metadata,
    .get_track_frames = dsdiff_source_get_track_frames,
    .set_keep_pauses = dsdiff_source_set_keep_pauses,
    .destroy = dsdiff_source_destroy
};

/*============================================================================
 * Factory Function
 *============================================================================*/

int dsdpipe_source_dsdiff_create(dsdpipe_source_t *source)
{
    dsdpipe_source_dsdiff_ctx_t *ctx;

    if (!source) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    ctx = (dsdpipe_source_dsdiff_ctx_t *)sa_calloc(1, sizeof(*ctx));
    if (!ctx) {
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }

    source->type = DSDPIPE_SOURCE_DSDIFF;
    source->ops = &s_dsdiff_source_ops;
    source->ctx = ctx;
    source->is_open = false;

    return DSDPIPE_OK;
}
