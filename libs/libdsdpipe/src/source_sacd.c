/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief SACD ISO source implementation using libsacd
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

#include <sacd_sidecar.h>

#include <libsacd/sacd.h>
#include <libdsdpipe/metadata_tags.h>
#include <libsautil/log.h>
#include <libsautil/mem.h>
#include <libsautil/sastring.h>

#include <stddef.h>
#include <string.h>
#include <stdio.h>

/*============================================================================
 * Constants
 *============================================================================*/

/** Maximum DST frame buffer size */
#define SACD_SOURCE_FRAME_BUFFER_SIZE   (SACD_MAX_DST_SIZE)

/** Text channel to use for metadata (1 = primary language) */
#define SACD_TEXT_CHANNEL               1

/*============================================================================
 * SACD Source Context
 *============================================================================*/

typedef struct dsdpipe_source_sacd_ctx_s {
    /* Configuration */
    dsdpipe_channel_type_t channel_type;   /**< Stereo or multichannel */
    char *path;                             /**< Path to ISO file */
    sacd_input_t *input;                    /**< Used instead of the path; NULL once it is open */

    /* libsacd reader */
    sacd_t *sacd;                           /**< SACD reader context */

    /* Cached format info */
    dsdpipe_format_t format;               /**< Audio format */
    uint8_t track_count;                    /**< Number of tracks */
    frame_format_t frame_format;            /**< DST or DSD format */

    /* Playback state */
    uint8_t current_track;                  /**< Current track (1-based) */
    uint32_t current_frame;                 /**< Current frame within track */
    uint32_t track_index_start;             /**< Start frame of current track */
    uint32_t track_frame_length;            /**< Length of current track in frames */

    /* Frame buffer for reading */
    uint8_t *frame_buffer;                  /**< Buffer for reading frames */

    /* State flags */
    bool is_open;                           /**< Whether source is open */
    bool keep_pauses;                       /**< Whether a track includes the pause after it */

    /* Tags that were edited, see libs/libsacdsidecar */
    dsdpipe_metadata_t *edits;              /**< One per track, empty if it was not edited */
} dsdpipe_source_sacd_ctx_t;

/*============================================================================
 * Helper Functions
 *============================================================================*/

/**
 * @brief Maps libsacd channel_t to dsdpipe_channel_type_t
 */
static channel_t map_channel_type(dsdpipe_channel_type_t type)
{
    return (type == DSDPIPE_CHANNEL_MULTICHANNEL) ? MULTI_CHANNEL : TWO_CHANNEL;
}

/**
 * @brief Length of a track as it is read
 * @param pause Receives the part at the end that is a kept pause (may be NULL)
 */
static int get_track_length(dsdpipe_source_sacd_ctx_t *ctx, uint8_t track_number,
                            uint32_t *frames, uint32_t *pause)
{
    uint32_t pause_frames = 0;
    int result = sacd_get_track_frame_length(ctx->sacd, track_number, frames);

    if (result == SACD_OK && ctx->keep_pauses && track_number < ctx->track_count) {
        result = sacd_get_track_pause(ctx->sacd, (uint8_t)(track_number + 1), &pause_frames);
    }
    if (result != SACD_OK) {
        return DSDPIPE_ERROR_READ;
    }

    *frames += pause_frames;
    if (pause) {
        *pause = pause_frames;
    }
    return DSDPIPE_OK;
}

/**
 * @brief Formats ISRC code into a string
 */
static void format_isrc(const area_isrc_t *isrc, char *out, size_t out_size)
{
    if (!isrc || !out || out_size < 13) {
        if (out && out_size > 0) {
            out[0] = '\0';
        }
        return;
    }

    /* Check if ISRC is all zeros (not available) */
    bool is_empty = true;
    for (int i = 0; i < 2 && is_empty; i++) {
        if (isrc->country_code[i] != '\0') is_empty = false;
    }
    for (int i = 0; i < 3 && is_empty; i++) {
        if (isrc->owner_code[i] != '\0') is_empty = false;
    }

    if (is_empty) {
        out[0] = '\0';
        return;
    }

    /* Format: CC-OOO-YY-NNNNN (12 chars total without dashes) */
#ifdef _MSC_VER
    sprintf_s(out, out_size, "%c%c%c%c%c%c%c%c%c%c%c%c",
#else
    snprintf(out, out_size, "%c%c%c%c%c%c%c%c%c%c%c%c",
#endif
             isrc->country_code[0], isrc->country_code[1],
             isrc->owner_code[0], isrc->owner_code[1], isrc->owner_code[2],
             isrc->recording_year[0], isrc->recording_year[1],
             isrc->designation_code[0], isrc->designation_code[1],
             isrc->designation_code[2], isrc->designation_code[3],
             isrc->designation_code[4]);
}

/*============================================================================
 * Edited Tags
 *============================================================================*/

/** @brief Whether the texts of a tag replace those of the disc; without any they do not */
static bool has_texts(const dsdpipe_metadata_t *edit)
{
    return metadata_tags_count(edit->tags) > 0;
}

static sacd_sidecar_result_t store_edit(void *opaque, sacd_sidecar_area_t area, int track,
                                        uint8_t *tag, size_t size)
{
    dsdpipe_source_sacd_ctx_t *ctx = (dsdpipe_source_sacd_ctx_t *)opaque;
    const sacd_sidecar_area_t selected = ctx->channel_type == DSDPIPE_CHANNEL_MULTICHANNEL
                                             ? SACD_SIDECAR_MULTICHANNEL : SACD_SIDECAR_STEREO;
    int parsed = ID3_PARSE_OK;

    if (area == selected && track > ctx->track_count) {
        parsed = ID3_PARSE_ERROR_INVALID;
    } else if (area == selected) {
        dsdpipe_metadata_t *edit = &ctx->edits[track - 1];
        dsdpipe_metadata_free(edit);
        if (tag) {
            parsed = id3_parse_to_metadata(tag, size, edit);
        }
    }
    sa_free(tag);

    switch (parsed) {
    case ID3_PARSE_OK: return SACD_SIDECAR_OK;
    case ID3_PARSE_ERROR_MEMORY: return SACD_SIDECAR_ERROR_MEMORY;
    default: return SACD_SIDECAR_ERROR_FORMAT;
    }
}

static void free_edits(dsdpipe_source_sacd_ctx_t *ctx)
{
    for (int i = 0; ctx->edits && i < ctx->track_count; i++) {
        dsdpipe_metadata_free(&ctx->edits[i]);
    }
    sa_freep(&ctx->edits);
}

/**
 * @brief Read the edits next to the image; those that can be read are used
 */
static int read_edits(dsdpipe_source_sacd_ctx_t *ctx)
{
    char *path = sacd_sidecar_path(ctx->path);

    ctx->edits = (dsdpipe_metadata_t *)sa_calloc((size_t)ctx->track_count + 1,
                                                  sizeof(*ctx->edits));
    if (!path || !ctx->edits) {
        sa_free(path);
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }

    const sacd_sidecar_result_t result = sacd_sidecar_read(path, store_edit, ctx);
    if (result == SACD_SIDECAR_ERROR_IO || result == SACD_SIDECAR_ERROR_FORMAT) {
        sa_log(NULL, SA_LOG_WARNING, "Not all edited tags can be used, the file is %s: %s\n",
               result == SACD_SIDECAR_ERROR_IO ? "unreadable" : "damaged", path);
    }
    sa_free(path);
    return result == SACD_SIDECAR_ERROR_MEMORY ? DSDPIPE_ERROR_OUT_OF_MEMORY : DSDPIPE_OK;
}

/**
 * @brief Replace the texts of a disc track with those of its edited tag
 *
 * Numbers and times stay, because the audio and the file names depend on them.
 */
static int apply_track_edit(const dsdpipe_metadata_t *edit, dsdpipe_metadata_t *metadata)
{
    if (!has_texts(edit)) {
        return edit->picture.data ? dsdpipe_picture_share(&metadata->picture, &edit->picture)
                                  : DSDPIPE_OK;
    }

    dsdpipe_metadata_t disc = *metadata;
    dsdpipe_metadata_init(metadata);
    int result = dsdpipe_metadata_copy(metadata, edit);

    dsdpipe_copy_string(&result, &metadata->catalog_number, disc.catalog_number);
    metadata->track_number = disc.track_number;
    metadata->track_total = disc.track_total;
    metadata->start_frame = disc.start_frame;
    metadata->duration_frames = disc.duration_frames;
    metadata->duration_seconds = disc.duration_seconds;
    metadata->pause_seconds = disc.pause_seconds;

    dsdpipe_metadata_free(&disc);
    return result;
}

static char *const *text_field(const dsdpipe_metadata_t *metadata, size_t offset)
{
    return (char *const *)((const char *)metadata + offset);
}

/**
 * @brief Use what the edited tags of all tracks have in common for the album
 */
static int apply_album_edits(const dsdpipe_source_sacd_ctx_t *ctx, dsdpipe_metadata_t *metadata)
{
    static const size_t texts[] = {
        offsetof(dsdpipe_metadata_t, album_title), offsetof(dsdpipe_metadata_t, album_artist),
        offsetof(dsdpipe_metadata_t, album_publisher),
        offsetof(dsdpipe_metadata_t, album_copyright), offsetof(dsdpipe_metadata_t, genre),
    };
    const dsdpipe_metadata_t *first = ctx->edits;
    bool same_picture = first->picture.data != NULL;
    bool all_edited = has_texts(first);
    bool same_date = first->year > 0;
    bool same_disc = first->disc_number > 0;
    int result = DSDPIPE_OK;

    for (int i = 1; i < ctx->track_count; i++) {
        const dsdpipe_metadata_t *edit = &ctx->edits[i];

        same_picture = same_picture && dsdpipe_picture_equal(&edit->picture, &first->picture);
        all_edited = all_edited && has_texts(edit);
        same_date = same_date && edit->year == first->year && edit->month == first->month &&
                    edit->day == first->day;
        same_disc = same_disc && edit->disc_number == first->disc_number &&
                    edit->disc_total == first->disc_total;
    }

    for (size_t t = 0; all_edited && t < sizeof(texts) / sizeof(texts[0]); t++) {
        const char *text = *text_field(first, texts[t]);
        bool same = text && text[0];

        for (int i = 1; same && i < ctx->track_count; i++) {
            const char *other = *text_field(&ctx->edits[i], texts[t]);
            same = other && strcmp(other, text) == 0;
        }
        if (same) {
            dsdpipe_copy_string(&result, (char **)((char *)metadata + texts[t]), text);
        }
    }
    if (all_edited && same_date) {
        metadata->year = first->year;
        metadata->month = first->month;
        metadata->day = first->day;
    }
    if (all_edited && same_disc) {
        metadata->disc_number = first->disc_number;
        metadata->disc_total = first->disc_total;
    }
    if (same_picture) {
        dsdpipe_keep_error(&result, dsdpipe_picture_share(&metadata->picture, &first->picture));
    }
    return result;
}

/*============================================================================
 * Source Operations
 *============================================================================*/

static void sacd_source_close(void *ctx);

static int sacd_source_open(void *ctx, const char *path)
{
    dsdpipe_source_sacd_ctx_t *sacd_ctx = (dsdpipe_source_sacd_ctx_t *)ctx;
    int result;
    channel_t ch_type;
    uint16_t channel_count;
    uint32_t sample_rate;

    if (!sacd_ctx || !path) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    /* Store path */
    sacd_ctx->path = dsdpipe_strdup(path);
    if (!sacd_ctx->path) {
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }

    /* Create SACD reader */
    sacd_ctx->sacd = sacd_create();
    if (!sacd_ctx->sacd) {
        sa_free(sacd_ctx->path);
        sacd_ctx->path = NULL;
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }

    /* Initialize reader - open the ISO file */
    if (sacd_ctx->input) {
        result = sacd_init_input(sacd_ctx->sacd, sacd_ctx->input, 1, 1);
        sacd_ctx->input = NULL;
    } else {
        result = sacd_init(sacd_ctx->sacd, path, 1, 1);
    }
    if (result != SACD_OK) {
        sacd_destroy(sacd_ctx->sacd);
        sacd_ctx->sacd = NULL;
        sa_free(sacd_ctx->path);
        sacd_ctx->path = NULL;
        return DSDPIPE_ERROR_SOURCE_OPEN;
    }

    /* Select the requested channel type (stereo or multichannel) */
    ch_type = map_channel_type(sacd_ctx->channel_type);
    result = sacd_select_channel_type(sacd_ctx->sacd, ch_type);
    if (result != SACD_OK) {
        /* Requested area not available on disc */
        sacd_close(sacd_ctx->sacd);
        sacd_destroy(sacd_ctx->sacd);
        sacd_ctx->sacd = NULL;
        sa_free(sacd_ctx->path);
        sacd_ctx->path = NULL;
        return DSDPIPE_ERROR_UNSUPPORTED;
    }

    /* Get track count */
    result = sacd_get_track_count(sacd_ctx->sacd, &sacd_ctx->track_count);
    if (result != SACD_OK) {
        sacd_close(sacd_ctx->sacd);
        sacd_destroy(sacd_ctx->sacd);
        sacd_ctx->sacd = NULL;
        sa_free(sacd_ctx->path);
        sacd_ctx->path = NULL;
        return DSDPIPE_ERROR_SOURCE_OPEN;
    }

    /* Get audio format information */
    result = sacd_get_area_channel_count(sacd_ctx->sacd, &channel_count);
    if (result != SACD_OK) {
        sacd_close(sacd_ctx->sacd);
        sacd_destroy(sacd_ctx->sacd);
        sacd_ctx->sacd = NULL;
        sa_free(sacd_ctx->path);
        sacd_ctx->path = NULL;
        return DSDPIPE_ERROR_SOURCE_OPEN;
    }

    result = sacd_get_area_sample_frequency(sacd_ctx->sacd, &sample_rate);
    if (result != SACD_OK) {
        sacd_close(sacd_ctx->sacd);
        sacd_destroy(sacd_ctx->sacd);
        sacd_ctx->sacd = NULL;
        sa_free(sacd_ctx->path);
        sacd_ctx->path = NULL;
        return DSDPIPE_ERROR_SOURCE_OPEN;
    }

    result = sacd_get_area_frame_format_enum(sacd_ctx->sacd, &sacd_ctx->frame_format);
    if (result != SACD_OK) {
        sacd_close(sacd_ctx->sacd);
        sacd_destroy(sacd_ctx->sacd);
        sacd_ctx->sacd = NULL;
        sa_free(sacd_ctx->path);
        sacd_ctx->path = NULL;
        return DSDPIPE_ERROR_SOURCE_OPEN;
    }

    /* Fill in format structure */
    sacd_ctx->format.type = (sacd_ctx->frame_format == FRAME_FORMAT_DST)
                            ? DSDPIPE_FORMAT_DST
                            : DSDPIPE_FORMAT_DSD_RAW;
    sacd_ctx->format.sample_rate = sample_rate;
    sacd_ctx->format.channel_count = channel_count;
    sacd_ctx->format.bits_per_sample = 1;  /* DSD is 1-bit */
    sacd_ctx->format.frame_rate = SACD_FRAMES_PER_SEC;

    /* Allocate frame buffer */
    sacd_ctx->frame_buffer = sa_malloc(SACD_SOURCE_FRAME_BUFFER_SIZE);
    if (!sacd_ctx->frame_buffer) {
        sacd_close(sacd_ctx->sacd);
        sacd_destroy(sacd_ctx->sacd);
        sacd_ctx->sacd = NULL;
        sa_free(sacd_ctx->path);
        sacd_ctx->path = NULL;
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }

    sacd_ctx->is_open = true;
    sacd_ctx->current_track = 0;
    sacd_ctx->current_frame = 0;

    result = read_edits(sacd_ctx);
    if (result != DSDPIPE_OK) {
        sacd_source_close(sacd_ctx);
    }
    return result;
}

static void sacd_source_close(void *ctx)
{
    dsdpipe_source_sacd_ctx_t *sacd_ctx = (dsdpipe_source_sacd_ctx_t *)ctx;

    if (!sacd_ctx) {
        return;
    }

    free_edits(sacd_ctx);

    if (sacd_ctx->frame_buffer) {
        sa_free(sacd_ctx->frame_buffer);
        sacd_ctx->frame_buffer = NULL;
    }

    if (sacd_ctx->sacd) {
        sacd_close(sacd_ctx->sacd);
        sacd_destroy(sacd_ctx->sacd);
        sacd_ctx->sacd = NULL;
    }

    if (sacd_ctx->path) {
        sa_free(sacd_ctx->path);
        sacd_ctx->path = NULL;
    }

    sacd_ctx->is_open = false;
}

static int sacd_source_get_track_count(void *ctx, uint8_t *count)
{
    dsdpipe_source_sacd_ctx_t *sacd_ctx = (dsdpipe_source_sacd_ctx_t *)ctx;

    if (!sacd_ctx || !count) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    if (!sacd_ctx->is_open) {
        return DSDPIPE_ERROR_NOT_CONFIGURED;
    }

    *count = sacd_ctx->track_count;
    return DSDPIPE_OK;
}

static int sacd_source_get_format(void *ctx, dsdpipe_format_t *format)
{
    dsdpipe_source_sacd_ctx_t *sacd_ctx = (dsdpipe_source_sacd_ctx_t *)ctx;

    if (!sacd_ctx || !format) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    if (!sacd_ctx->is_open) {
        return DSDPIPE_ERROR_NOT_CONFIGURED;
    }

    *format = sacd_ctx->format;
    return DSDPIPE_OK;
}

static int sacd_source_seek_track(void *ctx, uint8_t track_number)
{
    dsdpipe_source_sacd_ctx_t *sacd_ctx = (dsdpipe_source_sacd_ctx_t *)ctx;
    int result;

    if (!sacd_ctx) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    if (!sacd_ctx->is_open) {
        return DSDPIPE_ERROR_NOT_CONFIGURED;
    }

    if (track_number == 0 || track_number > sacd_ctx->track_count) {
        return DSDPIPE_ERROR_TRACK_NOT_FOUND;
    }

    /* Get track timing information */
    result = sacd_get_track_index_start(sacd_ctx->sacd, track_number, 1,
                                         &sacd_ctx->track_index_start);
    if (result != SACD_OK) {
        return DSDPIPE_ERROR_READ;
    }

    result = get_track_length(sacd_ctx, track_number, &sacd_ctx->track_frame_length, NULL);
    if (result != DSDPIPE_OK) {
        return result;
    }

    sacd_ctx->current_track = track_number;
    sacd_ctx->current_frame = 0;

    return DSDPIPE_OK;
}

static int sacd_source_seek_frame(void *ctx, uint64_t frame)
{
    dsdpipe_source_sacd_ctx_t *sacd_ctx = (dsdpipe_source_sacd_ctx_t *)ctx;

    if (frame > sacd_ctx->track_frame_length) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }
    sacd_ctx->current_frame = (uint32_t)frame;
    return DSDPIPE_OK;
}

/**
 * @brief Read a frame of the area; the buffer stays empty if it is missing or damaged
 */
static int read_area_frame(dsdpipe_source_sacd_ctx_t *sacd_ctx, uint32_t frame,
                           dsdpipe_buffer_t *buffer)
{
    uint32_t frames_to_read = 1;
    uint16_t frame_size = 0;
    int result = sacd_get_sound_data(sacd_ctx->sacd, sacd_ctx->frame_buffer, frame,
                                     &frames_to_read, &frame_size);

    if (result == SACD_SOURCE_LOST) {
        return DSDPIPE_ERROR_READ;
    }
    if (result != SACD_OK || frames_to_read == 0) {
        frame_size = 0;
    }
    if (frame_size > buffer->capacity) {
        return DSDPIPE_ERROR_INTERNAL;
    }

    memcpy(buffer->data, sacd_ctx->frame_buffer, frame_size);
    buffer->size = frame_size;
    buffer->format = sacd_ctx->format;
    return DSDPIPE_OK;
}

static int sacd_source_read_frame(void *ctx, dsdpipe_buffer_t *buffer)
{
    dsdpipe_source_sacd_ctx_t *sacd_ctx = (dsdpipe_source_sacd_ctx_t *)ctx;
    int result;

    if (!sacd_ctx || !buffer) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    if (!sacd_ctx->is_open) {
        return DSDPIPE_ERROR_NOT_CONFIGURED;
    }

    if (sacd_ctx->current_track == 0) {
        return DSDPIPE_ERROR_TRACK_NOT_FOUND;
    }

    if (sacd_ctx->current_frame >= sacd_ctx->track_frame_length) {
        return DSDPIPE_END_OF_TRACK;
    }

    result = read_area_frame(sacd_ctx, sacd_ctx->track_index_start + sacd_ctx->current_frame,
                             buffer);
    if (result == DSDPIPE_OK) {
        sacd_ctx->current_frame++;
    }
    return result;
}

static int sacd_source_read_outside(void *ctx, dsdpipe_frame_role_t role,
                                    dsdpipe_buffer_t *buffer)
{
    dsdpipe_source_sacd_ctx_t *sacd_ctx = (dsdpipe_source_sacd_ctx_t *)ctx;

    if (role == DSDPIPE_FRAME_BEFORE) {
        if (sacd_ctx->track_index_start == 0) {
            return DSDPIPE_OK;
        }
        return read_area_frame(sacd_ctx, sacd_ctx->track_index_start - 1, buffer);
    }

    /* The track itself is complete, whatever happens to the source now */
    if (read_area_frame(sacd_ctx, sacd_ctx->track_index_start + sacd_ctx->track_frame_length,
                        buffer) != DSDPIPE_OK) {
        buffer->size = 0;
    }
    return DSDPIPE_OK;
}

/**
 * @brief Read the album texts of the disc, without edits
 */
static int read_disc_album(dsdpipe_source_sacd_ctx_t *sacd_ctx, dsdpipe_metadata_t *metadata)
{
    const char *text = NULL;
    uint16_t year;
    uint8_t month, day;
    uint16_t disc_count, disc_seq;
    uint8_t genre_table;
    uint16_t genre_index;
    int result;
    int copied = DSDPIPE_OK;

    if (!sacd_ctx || !metadata) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    if (!sacd_ctx->is_open || !sacd_ctx->sacd) {
        return DSDPIPE_ERROR_NOT_CONFIGURED;
    }

    /* Initialize metadata structure */
    dsdpipe_metadata_init(metadata);

    /* Album title */
    result = sacd_get_album_text(sacd_ctx->sacd, SACD_TEXT_CHANNEL,
                                        ALBUM_TEXT_TYPE_TITLE, &text);
    if (result == SACD_OK && text && text[0]) {
        dsdpipe_copy_string(&copied, &metadata->album_title, text);
    }

    /* Album artist */
    result = sacd_get_album_text(sacd_ctx->sacd, SACD_TEXT_CHANNEL,
                                        ALBUM_TEXT_TYPE_ARTIST, &text);
    if (result == SACD_OK && text && text[0]) {
        dsdpipe_copy_string(&copied, &metadata->album_artist, text);
    }

    /* Publisher */
    result = sacd_get_album_text(sacd_ctx->sacd, SACD_TEXT_CHANNEL,
                                        ALBUM_TEXT_TYPE_PUBLISHER, &text);
    if (result == SACD_OK && text && text[0]) {
        dsdpipe_copy_string(&copied, &metadata->album_publisher, text);
    }

    /* Copyright */
    result = sacd_get_album_text(sacd_ctx->sacd, SACD_TEXT_CHANNEL,
                                        ALBUM_TEXT_TYPE_COPYRIGHT, &text);
    if (result == SACD_OK && text && text[0]) {
        dsdpipe_copy_string(&copied, &metadata->album_copyright, text);
    }

    /* Catalog number */
    result = sacd_get_album_catalog_num(sacd_ctx->sacd, &text);
    if (result == SACD_OK && text && text[0]) {
        dsdpipe_copy_string(&copied, &metadata->catalog_number, text);
    }

    /* Date */
    result = sacd_get_disc_date(sacd_ctx->sacd, &year, &month, &day);
    if (result == SACD_OK) {
        metadata->year = year;
        metadata->month = month;
        metadata->day = day;
    }

    /* Genre */
    result = sacd_get_disc_genre(sacd_ctx->sacd, 1, &genre_table, &genre_index);
    if (result == SACD_OK) {
        const char *genre_str = sacd_genre_string(genre_table, genre_index);
        if (genre_str) {
            dsdpipe_copy_string(&copied, &metadata->genre, genre_str);
        }
    }

    /* Track total */
    metadata->track_total = sacd_ctx->track_count;

    /* Disc information */
    result = sacd_get_album_disc_count(sacd_ctx->sacd, &disc_count);
    if (result == SACD_OK) {
        metadata->disc_total = disc_count;
    }

    result = sacd_get_disc_sequence_num(sacd_ctx->sacd, &disc_seq);
    if (result == SACD_OK) {
        metadata->disc_number = disc_seq;
    }

    return copied;
}

static int sacd_source_get_album_metadata(void *ctx, dsdpipe_metadata_t *metadata)
{
    dsdpipe_source_sacd_ctx_t *sacd_ctx = (dsdpipe_source_sacd_ctx_t *)ctx;
    int result = read_disc_album(sacd_ctx, metadata);

    return result == DSDPIPE_OK ? apply_album_edits(sacd_ctx, metadata) : result;
}

static int sacd_source_get_track_metadata(void *ctx, uint8_t track_number,
                                          dsdpipe_metadata_t *metadata)
{
    dsdpipe_source_sacd_ctx_t *sacd_ctx = (dsdpipe_source_sacd_ctx_t *)ctx;
    const char *text = NULL;
    area_isrc_t isrc;
    uint32_t frame_length, pause_length;
    uint8_t genre_table;
    uint16_t genre_index;
    int result;
    int copied = DSDPIPE_OK;

    if (!sacd_ctx || !metadata) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    if (!sacd_ctx->is_open || !sacd_ctx->sacd) {
        return DSDPIPE_ERROR_NOT_CONFIGURED;
    }

    if (track_number == 0 || track_number > sacd_ctx->track_count) {
        return DSDPIPE_ERROR_TRACK_NOT_FOUND;
    }

    /* Start with album metadata (album_title, album_artist, year, etc.) */
    result = read_disc_album(sacd_ctx, metadata);
    if (result != DSDPIPE_OK) {
        return result;
    }

    /* Track title */
    result = sacd_get_track_text(sacd_ctx->sacd, track_number,
                                        SACD_TEXT_CHANNEL, TRACK_TYPE_TITLE, &text);
    if (result == SACD_OK && text && text[0]) {
        dsdpipe_copy_string(&copied, &metadata->track_title, text);
    }

    /* Track performer */
    result = sacd_get_track_text(sacd_ctx->sacd, track_number,
                                        SACD_TEXT_CHANNEL, TRACK_TYPE_PERFORMER, &text);
    if (result == SACD_OK && text && text[0]) {
        dsdpipe_copy_string(&copied, &metadata->track_performer, text);
    }

    /* Track composer */
    result = sacd_get_track_text(sacd_ctx->sacd, track_number,
                                        SACD_TEXT_CHANNEL, TRACK_TYPE_COMPOSER, &text);
    if (result == SACD_OK && text && text[0]) {
        dsdpipe_copy_string(&copied, &metadata->track_composer, text);
    }

    /* Track arranger */
    result = sacd_get_track_text(sacd_ctx->sacd, track_number,
                                        SACD_TEXT_CHANNEL, TRACK_TYPE_ARRANGER, &text);
    if (result == SACD_OK && text && text[0]) {
        dsdpipe_copy_string(&copied, &metadata->track_arranger, text);
    }

    /* Track songwriter */
    result = sacd_get_track_text(sacd_ctx->sacd, track_number,
                                        SACD_TEXT_CHANNEL, TRACK_TYPE_SONGWRITER, &text);
    if (result == SACD_OK && text && text[0]) {
        dsdpipe_copy_string(&copied, &metadata->track_songwriter, text);
    }

    /* Track message */
    result = sacd_get_track_text(sacd_ctx->sacd, track_number,
                                        SACD_TEXT_CHANNEL, TRACK_TYPE_MESSAGE, &text);
    if (result == SACD_OK && text && text[0]) {
        dsdpipe_copy_string(&copied, &metadata->track_message, text);
    }

    /* ISRC */
    result = sacd_get_track_isrc_num(sacd_ctx->sacd, track_number, &isrc);
    if (result == SACD_OK) {
        format_isrc(&isrc, metadata->isrc, sizeof(metadata->isrc));
    }

    /* Track number and total */
    metadata->track_number = track_number;
    metadata->track_total = sacd_ctx->track_count;

    /* Track start position */
    {
        uint32_t index_start;
        result = sacd_get_track_index_start(sacd_ctx->sacd, track_number, 1, &index_start);
        if (result == SACD_OK) {
            metadata->start_frame = index_start;
        }
    }

    /* Track duration */
    result = get_track_length(sacd_ctx, track_number, &frame_length, &pause_length);
    if (result == DSDPIPE_OK) {
        metadata->duration_frames = frame_length;
        metadata->duration_seconds = (double)frame_length / SACD_FRAMES_PER_SEC;
        metadata->pause_seconds = (double)pause_length / SACD_FRAMES_PER_SEC;
    }

    /* Track genre */
    result = sacd_get_track_genre(sacd_ctx->sacd, track_number,
                                         &genre_table, &genre_index);
    if (result == SACD_OK) {
        const char *genre_str = sacd_genre_string(genre_table, genre_index);
        if (genre_str) {
            dsdpipe_copy_string(&copied, &metadata->genre, genre_str);
        }
    }

    /* Copy album-level info that applies to tracks */
    result = sacd_get_album_disc_count(sacd_ctx->sacd, &metadata->disc_total);
    (void)result;  /* Ignore error */
    result = sacd_get_disc_sequence_num(sacd_ctx->sacd, &metadata->disc_number);
    (void)result;  /* Ignore error */

    if (copied == DSDPIPE_OK) {
        copied = apply_track_edit(&sacd_ctx->edits[track_number - 1], metadata);
    }
    return copied;
}

static int sacd_source_get_track_frames(void *ctx, uint8_t track_number,
                                        uint64_t *frames)
{
    dsdpipe_source_sacd_ctx_t *sacd_ctx = (dsdpipe_source_sacd_ctx_t *)ctx;
    uint32_t frame_length;
    int result;

    if (!sacd_ctx || !frames) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    if (!sacd_ctx->is_open || !sacd_ctx->sacd) {
        return DSDPIPE_ERROR_NOT_CONFIGURED;
    }

    if (track_number == 0 || track_number > sacd_ctx->track_count) {
        return DSDPIPE_ERROR_TRACK_NOT_FOUND;
    }

    result = get_track_length(sacd_ctx, track_number, &frame_length, NULL);
    if (result != DSDPIPE_OK) {
        return result;
    }

    *frames = frame_length;
    return DSDPIPE_OK;
}

static void sacd_source_set_keep_pauses(void *ctx, bool keep_pauses)
{
    ((dsdpipe_source_sacd_ctx_t *)ctx)->keep_pauses = keep_pauses;
}

static void sacd_source_destroy(void *ctx)
{
    dsdpipe_source_sacd_ctx_t *sacd_ctx = (dsdpipe_source_sacd_ctx_t *)ctx;

    if (!sacd_ctx) {
        return;
    }

    sacd_source_close(ctx);
    sacd_input_close(sacd_ctx->input);
    sa_free(sacd_ctx);
}

/*============================================================================
 * Operations Table
 *============================================================================*/

static const dsdpipe_source_ops_t s_sacd_source_ops = {
    .open = sacd_source_open,
    .close = sacd_source_close,
    .get_track_count = sacd_source_get_track_count,
    .get_format = sacd_source_get_format,
    .seek_track = sacd_source_seek_track,
    .seek_frame = sacd_source_seek_frame,
    .read_frame = sacd_source_read_frame,
    .read_outside = sacd_source_read_outside,
    .get_album_metadata = sacd_source_get_album_metadata,
    .get_track_metadata = sacd_source_get_track_metadata,
    .get_track_frames = sacd_source_get_track_frames,
    .set_keep_pauses = sacd_source_set_keep_pauses,
    .destroy = sacd_source_destroy
};

/*============================================================================
 * Factory Function
 *============================================================================*/

int dsdpipe_source_sacd_create(dsdpipe_source_t *source, sacd_input_t *input,
                                dsdpipe_channel_type_t channel_type)
{
    dsdpipe_source_sacd_ctx_t *ctx;

    if (!source) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    ctx = (dsdpipe_source_sacd_ctx_t *)sa_calloc(1, sizeof(*ctx));
    if (!ctx) {
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }

    ctx->channel_type = channel_type;
    ctx->input = input;

    source->type = DSDPIPE_SOURCE_SACD;
    source->ops = &s_sacd_source_ops;
    source->ctx = ctx;
    source->is_open = false;

    return DSDPIPE_OK;
}
