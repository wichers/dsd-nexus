/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief DSF sink implementation using libdsf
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

#include <libdsf/dsf.h>
#include <libsautil/mem.h>
#include <libsautil/sa_path.h>
#include <libsautil/sastring.h>

#include <stdlib.h>
#include <string.h>

/*============================================================================
 * DSF Sink Context
 *============================================================================*/

typedef struct dsdpipe_sink_dsf_ctx_s {
    /* Configuration */
    char *base_path;                    /**< Base output path */
    int id3_version;                     /**< Of the ID3 tags, 0 for none */
    dsdpipe_track_format_t track_filename_format; /**< Track filename format */
    bool no_padding;                    /**< Move an incomplete block group to the next track */

    /* Current state */
    dsf_t *dsf_handle;                  /**< Current DSF file handle */
    dsdpipe_format_t format;           /**< Audio format */
    uint8_t current_track;              /**< Current track number */
    bool track_is_open;                 /**< Whether a track file is open */

    /* Audio that is held back without padding */
    uint8_t *rest;                      /**< Less than one block group, not written yet */
    size_t rest_size;                   /**< Bytes in rest */
    size_t group_size;                  /**< Bytes of one block for every channel */

    /* Current track metadata, which includes that of the album */
    dsdpipe_metadata_t track_metadata; /**< Current track metadata */
    bool have_track_metadata;           /**< Whether track metadata is set */

    /* Statistics */
    uint64_t frames_written;            /**< Total frames written */
    uint64_t bytes_written;             /**< Total bytes written */
    uint64_t tracks_written;            /**< Total tracks written */

    /* State flags */
    bool is_open;                       /**< Whether sink is open */
} dsdpipe_sink_dsf_ctx_t;

/*============================================================================
 * Helper Functions
 *============================================================================*/

/**
 * @brief Map channel count to DSF channel type
 */
static uint32_t get_dsf_channel_type(uint16_t channel_count)
{
    switch (channel_count) {
        case 1:  return DSF_CHANNEL_TYPE_MONO;
        case 2:  return DSF_CHANNEL_TYPE_STEREO;
        case 3:  return DSF_CHANNEL_TYPE_3_CHANNELS;
        case 4:  return DSF_CHANNEL_TYPE_QUAD;
        case 5:  return DSF_CHANNEL_TYPE_5_CHANNELS;
        case 6:  return DSF_CHANNEL_TYPE_5_1_CHANNELS;
        default: return channel_count;
    }
}

/**
 * @brief Generate output filename for a track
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

    char *full_path = sa_make_path(base_path, NULL, track_name, "dsf");
    sa_free(track_name);
    return full_path;
}

static int write_audio(dsdpipe_sink_dsf_ctx_t *dsf_ctx, const uint8_t *data, size_t size)
{
    size_t written = 0;

    if (dsf_write_audio_data(dsf_ctx->dsf_handle, data, size, &written) != DSF_SUCCESS) {
        return DSDPIPE_ERROR_WRITE;
    }
    dsf_ctx->bytes_written += written;
    return DSDPIPE_OK;
}

/**
 * @brief Write complete block groups and hold back what is left
 */
static int write_block_groups(dsdpipe_sink_dsf_ctx_t *dsf_ctx, const uint8_t *data, size_t size)
{
    int result;

    if (dsf_ctx->rest_size > 0 && size >= dsf_ctx->group_size - dsf_ctx->rest_size) {
        const size_t missing = dsf_ctx->group_size - dsf_ctx->rest_size;

        memcpy(dsf_ctx->rest + dsf_ctx->rest_size, data, missing);
        data += missing;
        size -= missing;
        dsf_ctx->rest_size = 0;
        result = write_audio(dsf_ctx, dsf_ctx->rest, dsf_ctx->group_size);
        if (result != DSDPIPE_OK) {
            return result;
        }
    }

    if (dsf_ctx->rest_size == 0) {
        const size_t complete = size - size % dsf_ctx->group_size;

        result = write_audio(dsf_ctx, data, complete);
        if (result != DSDPIPE_OK) {
            return result;
        }
        data += complete;
        size -= complete;
    }

    memcpy(dsf_ctx->rest + dsf_ctx->rest_size, data, size);
    dsf_ctx->rest_size += size;
    return DSDPIPE_OK;
}

/**
 * @brief Close the current track file if open
 *
 * @param keep_rest Leave the audio that is held back to the next track
 */
static int close_current_track(dsdpipe_sink_dsf_ctx_t *dsf_ctx, bool keep_rest)
{
    int result = DSDPIPE_OK;

    if (!dsf_ctx->dsf_handle) {
        return DSDPIPE_OK;
    }

    if (dsf_ctx->rest_size > 0 && !keep_rest) {
        result = write_audio(dsf_ctx, dsf_ctx->rest, dsf_ctx->rest_size);
        dsf_ctx->rest_size = 0;
    }

    int finalize_result = dsf_finalize(dsf_ctx->dsf_handle);
    int close_result = dsf_close(dsf_ctx->dsf_handle);
    dsf_free(dsf_ctx->dsf_handle);

    dsf_ctx->dsf_handle = NULL;
    dsf_ctx->track_is_open = false;

    if (finalize_result != DSF_SUCCESS || close_result != DSF_SUCCESS) {
        dsdpipe_keep_error(&result, DSDPIPE_ERROR_FILE_WRITE);
    }
    return result;
}

/*============================================================================
 * Sink Operations
 *============================================================================*/

static int dsf_sink_open(void *ctx, const char *path,
                         const dsdpipe_format_t *format,
                         const dsdpipe_metadata_t *metadata)
{
    dsdpipe_sink_dsf_ctx_t *dsf_ctx = (dsdpipe_sink_dsf_ctx_t *)ctx;

    if (!dsf_ctx || !path || !format) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    /* Store base path */
    dsf_ctx->base_path = dsdpipe_strdup(path);
    if (!dsf_ctx->base_path) {
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }

    /* Ensure output directory exists */
    if (sa_mkdir_p(path, NULL, 0755) != 0) {
        sa_free(dsf_ctx->base_path);
        dsf_ctx->base_path = NULL;
        return DSDPIPE_ERROR_FILE_CREATE;
    }

    /* Store format */
    dsf_ctx->format = *format;

    if (dsf_ctx->no_padding) {
        dsf_ctx->group_size = (size_t)DSF_BLOCK_SIZE_PER_CHANNEL * format->channel_count;
        dsf_ctx->rest_size = 0;
        dsf_ctx->rest = (uint8_t *)sa_malloc(dsf_ctx->group_size);
        if (!dsf_ctx->rest) {
            sa_free(dsf_ctx->base_path);
            dsf_ctx->base_path = NULL;
            return DSDPIPE_ERROR_OUT_OF_MEMORY;
        }
    }

    /* Initialize statistics */
    dsf_ctx->frames_written = 0;
    dsf_ctx->bytes_written = 0;
    dsf_ctx->tracks_written = 0;

    (void)metadata;  /* The metadata of each track includes that of the album */

    dsf_ctx->is_open = true;
    return DSDPIPE_OK;
}

static void dsf_sink_close(void *ctx)
{
    dsdpipe_sink_dsf_ctx_t *dsf_ctx = (dsdpipe_sink_dsf_ctx_t *)ctx;

    if (!dsf_ctx) {
        return;
    }

    /* Close any open track */
    close_current_track(dsf_ctx, false);
    dsdpipe_metadata_free(&dsf_ctx->track_metadata);
    dsf_ctx->have_track_metadata = false;
    sa_free(dsf_ctx->rest);
    dsf_ctx->rest = NULL;
    dsf_ctx->rest_size = 0;

    /* Free base path */
    if (dsf_ctx->base_path) {
        sa_free(dsf_ctx->base_path);
        dsf_ctx->base_path = NULL;
    }

    dsf_ctx->is_open = false;
}

static int dsf_sink_track_start(void *ctx, uint8_t track_number,
                                const dsdpipe_metadata_t *metadata)
{
    dsdpipe_sink_dsf_ctx_t *dsf_ctx = (dsdpipe_sink_dsf_ctx_t *)ctx;
    char *filename = NULL;
    uint32_t dsf_channel_type;
    int result;

    if (!dsf_ctx) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    if (!dsf_ctx->is_open) {
        return DSDPIPE_ERROR_NOT_CONFIGURED;
    }

    /* Without padding, the file of the previous track is still open */
    result = close_current_track(dsf_ctx, track_number == dsf_ctx->current_track + 1);
    if (result != DSDPIPE_OK) {
        return result;
    }

    /* Store track metadata for ID3 generation */
    dsf_ctx->have_track_metadata = metadata != NULL;
    if (metadata) {
        result = dsdpipe_metadata_copy(&dsf_ctx->track_metadata, metadata);
        if (result != DSDPIPE_OK) {
            return result;
        }
    }

    dsf_ctx->current_track = track_number;

    /* Generate output filename */
    filename = generate_track_filename(dsf_ctx->base_path, metadata,
                                       dsf_ctx->track_filename_format);
    if (!filename) {
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }

    /* Allocate DSF handle */
    result = dsf_alloc(&dsf_ctx->dsf_handle);
    if (result != DSF_SUCCESS) {
        sa_free(filename);
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }

    /* Map channel count to DSF channel type */
    dsf_channel_type = get_dsf_channel_type(dsf_ctx->format.channel_count);

    /* Create DSF file */
    result = dsf_create(dsf_ctx->dsf_handle,
                        filename,
                        dsf_ctx->format.sample_rate,
                        dsf_channel_type,
                        dsf_ctx->format.channel_count,
                        1);  /* bits_per_sample = 1 for DSD */

    sa_free(filename);

    if (result != DSF_SUCCESS) {
        dsf_free(dsf_ctx->dsf_handle);
        dsf_ctx->dsf_handle = NULL;
        return DSDPIPE_ERROR_SINK_OPEN;
    }

    dsf_ctx->track_is_open = true;
    return DSDPIPE_OK;
}

/**
 * @brief Write the metadata of the current track as its ID3 tag
 */
static int write_id3_tag(dsdpipe_sink_dsf_ctx_t *dsf_ctx)
{
    const dsdpipe_metadata_t *metadata = &dsf_ctx->track_metadata;
    uint8_t *data = NULL;
    size_t size = 0;
    int result = dsdpipe_id3_render_version(metadata,
                                            metadata->track_number > 0 ? metadata->track_number
                                                                       : dsf_ctx->current_track,
                                            dsf_ctx->id3_version, &data, &size);

    if (result != DSDPIPE_OK) {
        return result;
    }

    result = dsf_write_metadata(dsf_ctx->dsf_handle, data, size);
    free(data);

    if (result == DSF_ERROR_OUT_OF_MEMORY) {
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }
    return result == DSF_SUCCESS ? DSDPIPE_OK : DSDPIPE_ERROR_FILE_WRITE;
}

static int dsf_sink_track_end(void *ctx, uint8_t track_number)
{
    dsdpipe_sink_dsf_ctx_t *dsf_ctx = (dsdpipe_sink_dsf_ctx_t *)ctx;
    int result = DSDPIPE_OK;

    if (!dsf_ctx) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    if (!dsf_ctx->track_is_open || !dsf_ctx->dsf_handle) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    (void)track_number;  /* Unused, we track current_track internally */

    /* Write ID3 metadata if enabled */
    if (dsf_ctx->id3_version && dsf_ctx->have_track_metadata) {
        result = write_id3_tag(dsf_ctx);
    }

    /* Only the next track shows where the rest of the audio belongs */
    if (!dsf_ctx->no_padding) {
        dsdpipe_keep_error(&result, close_current_track(dsf_ctx, false));
    }
    if (result == DSDPIPE_OK) {
        dsf_ctx->tracks_written++;
    }
    return result;
}

static int dsf_sink_write_frame(void *ctx, const dsdpipe_buffer_t *buffer)
{
    dsdpipe_sink_dsf_ctx_t *dsf_ctx = (dsdpipe_sink_dsf_ctx_t *)ctx;
    int result;

    if (!dsf_ctx || !buffer) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    if (!dsf_ctx->track_is_open || !dsf_ctx->dsf_handle) {
        return DSDPIPE_ERROR_NOT_CONFIGURED;
    }

    /* DSF only accepts DSD data, not DST */
    if (buffer->format.type == DSDPIPE_FORMAT_DST) {
        return DSDPIPE_ERROR_UNSUPPORTED;
    }

    /* Write audio data to DSF file */
    /* Note: dsf_write_audio_data expects DSDIFF byte-interleaved format,
     * which is what libsacd/source_sacd provides after DST decoding */
    result = dsf_ctx->no_padding ? write_block_groups(dsf_ctx, buffer->data, buffer->size)
                                 : write_audio(dsf_ctx, buffer->data, buffer->size);
    if (result == DSDPIPE_OK) {
        dsf_ctx->frames_written++;
    }
    return result;
}

static int dsf_sink_finalize(void *ctx)
{
    dsdpipe_sink_dsf_ctx_t *dsf_ctx = (dsdpipe_sink_dsf_ctx_t *)ctx;

    if (!dsf_ctx) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    return close_current_track(dsf_ctx, false);
}

static uint32_t dsf_sink_get_capabilities(void *ctx)
{
    (void)ctx;
    /* DSF accepts DSD data and supports metadata (ID3) */
    return DSDPIPE_SINK_CAP_DSD | DSDPIPE_SINK_CAP_METADATA;
}

static void dsf_sink_destroy(void *ctx)
{
    dsdpipe_sink_dsf_ctx_t *dsf_ctx = (dsdpipe_sink_dsf_ctx_t *)ctx;

    if (!dsf_ctx) {
        return;
    }

    dsf_sink_close(ctx);
    sa_free(dsf_ctx);
}

/*============================================================================
 * Operations Table
 *============================================================================*/

static const dsdpipe_sink_ops_t s_dsf_sink_ops = {
    .open = dsf_sink_open,
    .close = dsf_sink_close,
    .track_start = dsf_sink_track_start,
    .track_end = dsf_sink_track_end,
    .write_frame = dsf_sink_write_frame,
    .finalize = dsf_sink_finalize,
    .get_capabilities = dsf_sink_get_capabilities,
    .destroy = dsf_sink_destroy
};

/*============================================================================
 * Factory Function
 *============================================================================*/

int dsdpipe_sink_dsf_create(dsdpipe_sink_t **sink,
                             const dsdpipe_sink_config_t *config)
{
    dsdpipe_sink_t *new_sink;
    dsdpipe_sink_dsf_ctx_t *ctx;

    if (!sink || !config) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    new_sink = (dsdpipe_sink_t *)sa_calloc(1, sizeof(*new_sink));
    if (!new_sink) {
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }

    ctx = (dsdpipe_sink_dsf_ctx_t *)sa_calloc(1, sizeof(*ctx));
    if (!ctx) {
        sa_free(new_sink);
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }

    /* Store configuration */
    ctx->id3_version = config->opts.dsf.id3_version;
    ctx->track_filename_format = config->track_filename_format;
    ctx->no_padding = config->opts.dsf.no_padding;

    /* Initialize metadata structures */
    dsdpipe_metadata_init(&ctx->track_metadata);

    new_sink->type = DSDPIPE_SINK_DSF;
    new_sink->ops = &s_dsf_sink_ops;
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
