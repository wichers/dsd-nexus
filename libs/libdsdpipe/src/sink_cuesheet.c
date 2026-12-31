/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief CUE sheet metadata sink
 * Generates CUE sheet files (.cue) for one file with all tracks, such as a DSDIFF
 * edit master, or for one file per track.
 * Timing is in MM:SS:FF format (75 frames per second, SACD standard).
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

#include <libdsdpipe/metadata_tags.h>
#include <libsautil/mem.h>
#include <libsautil/sa_path.h>
#include <libsautil/sastring.h>
#include <libsautil/compat.h>

#include <math.h>
#include <string.h>
#include <stdio.h>

/*============================================================================
 * Constants
 *============================================================================*/

/** Maximum number of tracks to collect */
#define CUE_MAX_TRACKS      255

/** Frame rate for CUE sheet timing (SACD/CD standard) */
#define CUE_FRAMES_PER_SEC  75

/** Maximum catalog number length (SACD disc_catalog_number is 16 bytes) */
#define CUE_MAX_CATALOG     17

/*============================================================================
 * Track Info Structure
 *============================================================================*/

typedef struct cue_track_info_s {
    uint8_t track_number;
    char *title;                    /**< Track title */
    char *performer;                /**< Track performer */
    char *audio_filename;           /**< File of this track, NULL if all tracks share one */
    char isrc[13];                  /**< ISRC code */
    double duration_seconds;        /**< Length in the audio file, with a kept pause */
    double pause_seconds;           /**< Length of the kept pause at the end */
} cue_track_info_t;

/*============================================================================
 * CUE Sink Context
 *============================================================================*/

typedef struct dsdpipe_sink_cue_ctx_s {
    /* Configuration */
    char *path;                     /**< Output CUE file path */
    char *audio_filename;           /**< File with all tracks, or NULL */
    char *track_extension;          /**< Of the files with one track each, or NULL */
    dsdpipe_track_format_t track_filename_format;

    /* Format info */
    dsdpipe_format_t format;

    /* Album metadata */
    char *album_title;
    char *album_artist;
    char *catalog_number;
    char *genre;
    uint16_t year;
    uint8_t month;
    uint8_t day;
    uint16_t disc_number;
    uint16_t disc_total;

    /* Track collection */
    cue_track_info_t tracks[CUE_MAX_TRACKS];
    uint8_t track_count;
    uint8_t current_track;

    /* State */
    bool is_open;
} dsdpipe_sink_cue_ctx_t;

/*============================================================================
 * Helper Functions
 *============================================================================*/

/**
 * @brief Escape quotes and trim whitespace for CUE sheet strings
 *
 * Replaces double quotes with escaped quotes and trims trailing whitespace.
 * Caller must free the returned string with sa_free().
 */
static char *cue_escape_string(const char *src)
{
    char *replaced;
    size_t len;

    if (!src || !src[0]) {
        return NULL;
    }

    replaced = sa_strireplace(src, "\"", "\\\"");
    if (!replaced) {
        return NULL;
    }

    /* Trim trailing whitespace */
    len = strlen(replaced);
    while (len > 0 && replaced[len - 1] == ' ') {
        replaced[--len] = '\0';
    }

    return replaced;
}

/**
 * @brief Write a line with a quoted text; a text that is absent or empty has no line
 * @return DSDPIPE_ERROR_OUT_OF_MEMORY if the text could not be prepared
 */
static int cue_write_text(FILE *fd, const char *before, const char *text, const char *after)
{
    char *escaped;

    if (!text || !text[0]) {
        return DSDPIPE_OK;
    }

    escaped = cue_escape_string(text);
    if (!escaped) {
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }
    fprintf(fd, "%s \"%s\"%s\n", before, escaped, after);
    sa_free(escaped);
    return DSDPIPE_OK;
}

static long long cue_frames(double seconds)
{
    return llround(seconds * CUE_FRAMES_PER_SEC);
}

static void cue_write_index(FILE *fd, int index, long long frames)
{
    fprintf(fd, "      INDEX %02d %02lld:%02lld:%02lld\n", index,
            frames / CUE_FRAMES_PER_SEC / 60,
            frames / CUE_FRAMES_PER_SEC % 60,
            frames % CUE_FRAMES_PER_SEC);
}

/*============================================================================
 * Sink Operations
 *============================================================================*/

static int cue_sink_open(void *ctx, const char *path,
                          const dsdpipe_format_t *format,
                          const dsdpipe_metadata_t *metadata)
{
    dsdpipe_sink_cue_ctx_t *cue_ctx = (dsdpipe_sink_cue_ctx_t *)ctx;

    if (!cue_ctx || !path) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    /* Store output path */
    cue_ctx->path = dsdpipe_strdup(path);
    if (!cue_ctx->path) {
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }

    /* Store format */
    if (format) {
        cue_ctx->format = *format;
    }

    /* Store album metadata */
    int copied = DSDPIPE_OK;
    if (metadata) {
        dsdpipe_copy_string(&copied, &cue_ctx->album_title, metadata->album_title);
        dsdpipe_copy_string(&copied, &cue_ctx->album_artist, metadata->album_artist);
        dsdpipe_copy_string(&copied, &cue_ctx->catalog_number, metadata->catalog_number);
        dsdpipe_copy_string(&copied, &cue_ctx->genre, metadata->genre);
        cue_ctx->year = metadata->year;
        cue_ctx->month = metadata->month;
        cue_ctx->day = metadata->day;
        cue_ctx->disc_number = metadata->disc_number;
        cue_ctx->disc_total = metadata->disc_total;
    }

    /* Initialize track collection */
    cue_ctx->track_count = 0;
    cue_ctx->current_track = 0;
    memset(cue_ctx->tracks, 0, sizeof(cue_ctx->tracks));

    cue_ctx->is_open = true;
    return copied;
}

static void cue_sink_close(void *ctx)
{
    dsdpipe_sink_cue_ctx_t *cue_ctx = (dsdpipe_sink_cue_ctx_t *)ctx;

    if (!cue_ctx) {
        return;
    }

    /* Free path */
    if (cue_ctx->path) {
        sa_free(cue_ctx->path);
        cue_ctx->path = NULL;
    }

    /* Free album metadata */
    if (cue_ctx->album_title) {
        sa_free(cue_ctx->album_title);
        cue_ctx->album_title = NULL;
    }
    if (cue_ctx->album_artist) {
        sa_free(cue_ctx->album_artist);
        cue_ctx->album_artist = NULL;
    }
    if (cue_ctx->catalog_number) {
        sa_free(cue_ctx->catalog_number);
        cue_ctx->catalog_number = NULL;
    }
    if (cue_ctx->genre) {
        sa_free(cue_ctx->genre);
        cue_ctx->genre = NULL;
    }

    /* Free track metadata */
    for (int i = 0; i < cue_ctx->track_count; i++) {
        if (cue_ctx->tracks[i].title) {
            sa_free(cue_ctx->tracks[i].title);
        }
        if (cue_ctx->tracks[i].performer) {
            sa_free(cue_ctx->tracks[i].performer);
        }
        sa_free(cue_ctx->tracks[i].audio_filename);
    }
    cue_ctx->track_count = 0;

    cue_ctx->is_open = false;
}

static int cue_sink_track_start(void *ctx, uint8_t track_number,
                                 const dsdpipe_metadata_t *metadata)
{
    dsdpipe_sink_cue_ctx_t *cue_ctx = (dsdpipe_sink_cue_ctx_t *)ctx;

    if (!cue_ctx || !cue_ctx->is_open) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    if (cue_ctx->track_count >= CUE_MAX_TRACKS) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    /* Store track info */
    cue_track_info_t *track = &cue_ctx->tracks[cue_ctx->track_count];
    track->track_number = track_number;

    int copied = DSDPIPE_OK;
    if (metadata) {
        dsdpipe_copy_string(&copied, &track->title, metadata->track_title);
        dsdpipe_copy_string(&copied, &track->performer,
                            metadata->track_performer ? metadata->track_performer
                                                      : cue_ctx->album_artist);
        if (metadata->isrc[0]) {
            sa_strlcpy(track->isrc, metadata->isrc, sizeof(track->isrc));
        }
        track->duration_seconds = metadata->duration_seconds;
        track->pause_seconds = metadata->pause_seconds;
    }
    if (cue_ctx->track_extension) {
        char *name = dsdpipe_get_track_filename(metadata, cue_ctx->track_filename_format);
        track->audio_filename = name ? sa_make_path(NULL, NULL, name, cue_ctx->track_extension)
                                     : NULL;
        sa_free(name);
        if (!track->audio_filename) {
            copied = DSDPIPE_ERROR_OUT_OF_MEMORY;
        }
    }

    cue_ctx->current_track = track_number;
    cue_ctx->track_count++;

    return copied;
}

static int cue_sink_track_end(void *ctx, uint8_t track_number)
{
    dsdpipe_sink_cue_ctx_t *cue_ctx = (dsdpipe_sink_cue_ctx_t *)ctx;

    if (!cue_ctx || !cue_ctx->is_open) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    (void)track_number;
    return DSDPIPE_OK;
}

static int cue_sink_write_frame(void *ctx, const dsdpipe_buffer_t *buffer)
{
    (void)ctx;
    (void)buffer;
    /* CUE sheet is metadata-only; timing comes from the lengths of the tracks */
    return DSDPIPE_OK;
}

static int cue_sink_finalize(void *ctx)
{
    dsdpipe_sink_cue_ctx_t *cue_ctx = (dsdpipe_sink_cue_ctx_t *)ctx;
    FILE *fd;
    int written = DSDPIPE_OK;

    if (!cue_ctx || !cue_ctx->is_open || !cue_ctx->path) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }
    fd = sa_fopen(cue_ctx->path, "wb");
    if (!fd) {
        return DSDPIPE_ERROR_FILE_CREATE;
    }

    /* Write UTF-8 BOM */
    fputc(0xef, fd);
    fputc(0xbb, fd);
    fputc(0xbf, fd);

    /* Write header comment */
    fprintf(fd, "\nREM Generated by libdsdpipe\n");

    /* Write genre */
    if (cue_ctx->genre && cue_ctx->genre[0]) {
        fprintf(fd, "REM GENRE %s\n", cue_ctx->genre);
    }

    /* Write date */
    if (cue_ctx->year > 0) {
        if (cue_ctx->month > 0 && cue_ctx->day > 0) {
            fprintf(fd, "REM DATE %04d-%02d-%02d\n",
                    cue_ctx->year, cue_ctx->month, cue_ctx->day);
        } else {
            fprintf(fd, "REM DATE %04d\n", cue_ctx->year);
        }
    }

    /* Write disc info */
    if (cue_ctx->disc_total > 1) {
        fprintf(fd, "REM DISC %d / %d\n", cue_ctx->disc_number, cue_ctx->disc_total);
    }

    /* Write performer */
    dsdpipe_keep_error(&written, cue_write_text(fd, "PERFORMER", cue_ctx->album_artist, ""));

    /* Write title */
    dsdpipe_keep_error(&written, cue_write_text(fd, "TITLE", cue_ctx->album_title, ""));

    /* Write catalog number (truncated to 16 chars, trimmed) */
    if (cue_ctx->catalog_number && cue_ctx->catalog_number[0]) {
        char catalog_buf[CUE_MAX_CATALOG];
        sa_strlcpy(catalog_buf, cue_ctx->catalog_number, sizeof(catalog_buf));

        /* Trim trailing whitespace */
        size_t len = strlen(catalog_buf);
        while (len > 0 && catalog_buf[len - 1] == ' ') {
            catalog_buf[--len] = '\0';
        }

        dsdpipe_keep_error(&written, cue_write_text(fd, "CATALOG", catalog_buf, ""));
    }

    /* Write audio file reference */
    if (!cue_ctx->track_extension) {
        const char *audio_file = cue_ctx->audio_filename
                                     ? cue_ctx->audio_filename : "audio.dff";
        dsdpipe_keep_error(&written, cue_write_text(fd, "FILE", audio_file, " WAVE"));
    }

    /* Write tracks at their positions in the audio file */
    {
        double position = 0.0;
        double pause = 0.0;         /* Kept at the end of the track before */

        for (int i = 0; i < cue_ctx->track_count; i++) {
            cue_track_info_t *track = &cue_ctx->tracks[i];

            if (track->audio_filename) {
                dsdpipe_keep_error(&written,
                                   cue_write_text(fd, "FILE", track->audio_filename, " WAVE"));
                position = 0.0;
                pause = 0.0;    /* It is in the file of the track before */
            }

            fprintf(fd, "  TRACK %02d AUDIO\n", track->track_number);

            /* Track title */
            dsdpipe_keep_error(&written, cue_write_text(fd, "      TITLE", track->title, ""));

            /* Track performer */
            dsdpipe_keep_error(&written, cue_write_text(fd, "      PERFORMER", track->performer, ""));

            /* ISRC */
            if (track->isrc[0]) {
                fprintf(fd, "      ISRC %s\n", track->isrc);
            }

            /* INDEX 00 (pre-gap) and INDEX 01 (track start) */
            long long start = cue_frames(position);
            long long pause_start = cue_frames(position - pause);
            if (pause_start < start) {
                cue_write_index(fd, 0, pause_start);
            }
            cue_write_index(fd, 1, start);

            position += track->duration_seconds;
            pause = track->pause_seconds;
        }
    }

    dsdpipe_keep_error(&written, dsdpipe_close_written_file(fd));
    return written;
}

static uint32_t cue_sink_get_capabilities(void *ctx)
{
    (void)ctx;
    /* Metadata-only sink */
    return DSDPIPE_SINK_CAP_METADATA | DSDPIPE_SINK_CAP_MARKERS;
}

static void cue_sink_destroy(void *ctx)
{
    dsdpipe_sink_cue_ctx_t *cue_ctx = (dsdpipe_sink_cue_ctx_t *)ctx;

    if (!cue_ctx) {
        return;
    }

    cue_sink_close(ctx);
    sa_free(cue_ctx->audio_filename);
    sa_free(cue_ctx->track_extension);
    sa_free(cue_ctx);
}

/*============================================================================
 * Operations Table
 *============================================================================*/

static const dsdpipe_sink_ops_t s_cue_sink_ops = {
    .open = cue_sink_open,
    .close = cue_sink_close,
    .track_start = cue_sink_track_start,
    .track_end = cue_sink_track_end,
    .write_frame = cue_sink_write_frame,
    .finalize = cue_sink_finalize,
    .get_capabilities = cue_sink_get_capabilities,
    .destroy = cue_sink_destroy
};

/*============================================================================
 * Factory Function
 *============================================================================*/

int dsdpipe_sink_cue_create(dsdpipe_sink_t *sink, const char *audio_filename,
                            const char *track_extension, dsdpipe_track_format_t format)
{
    dsdpipe_sink_cue_ctx_t *ctx;

    if (!sink) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    ctx = (dsdpipe_sink_cue_ctx_t *)sa_calloc(1, sizeof(*ctx));
    if (!ctx) {
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }

    int copied = DSDPIPE_OK;
    dsdpipe_copy_string(&copied, &ctx->audio_filename, audio_filename);
    dsdpipe_copy_string(&copied, &ctx->track_extension, track_extension);
    if (copied != DSDPIPE_OK) {
        cue_sink_destroy(ctx);
        return copied;
    }
    ctx->track_filename_format = format;

    sink->type = DSDPIPE_SINK_CUE;
    sink->ops = &s_cue_sink_ops;
    sink->ctx = ctx;
    sink->is_open = false;

    return DSDPIPE_OK;
}
