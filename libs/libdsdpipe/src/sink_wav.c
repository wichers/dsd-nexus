/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief WAV sink: one file per track, from the output of the PCM converter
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
#include "pcm_samples.h"
#include "wav_file.h"

#include <string.h>
#include <stdio.h>
#include <stdint.h>

#include <libsautil/mem.h>
#include <libsautil/sa_path.h>
#include <libsautil/sastring.h>
#include <libsautil/compat.h>

/*============================================================================
 * Constants
 *============================================================================*/

#define WAV_SINK_MAX_TEXTS 8

/** Largest sample that is written, in bytes */
#define WAV_SINK_MAX_SAMPLE 4

/*============================================================================
 * WAV Sink Context
 *============================================================================*/

typedef struct dsdpipe_sink_wav_ctx_s {
    /* Configuration */
    char *base_path;            /**< Base output path (without extension) */
    int bit_depth;              /**< Requested output bit depth (16, 24, 32) */
    dsdpipe_track_format_t track_filename_format; /**< Track filename format */

    dsdpipe_format_t format;   /**< Format of the PCM frames to write */

    /* Track state */
    uint8_t current_track;      /**< Current track number */
    dsdpipe_wav_file_t wav;     /**< File of the current track */
    dsdpipe_dither_t dither;    /**< For the 16-bit samples of the current track */

    int32_t *samples;           /**< Integer samples */
    uint8_t *bytes;             /**< Samples as they are written */
    size_t sample_capacity;     /**< Of both buffers */

    /* Album-level metadata (stored from open() for use in track_start()) */
    char *album_title;
    char *album_artist;
    char *album_copyright;
    char *genre;
    uint16_t year;
} dsdpipe_sink_wav_ctx_t;

/*============================================================================
 * Helper: Check whether the audio exceeds the 32-bit sizes of a RIFF file
 *============================================================================*/

/** Leaves room for the tags, which count too */
#define WAV_SINK_MAX_RIFF_AUDIO 0xF0000000u

static bool needs_rf64(const dsdpipe_sink_wav_ctx_t *ctx, const dsdpipe_metadata_t *metadata)
{
    const double bytes_per_second = (double)ctx->format.sample_rate * ctx->format.channel_count *
                                    (ctx->bit_depth / 8);

    return metadata && metadata->duration_seconds * bytes_per_second > WAV_SINK_MAX_RIFF_AUDIO;
}

/*============================================================================
 * Helper: Generate unique track filename
 *============================================================================*/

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

    char *full_path = sa_make_path(base_path, NULL, track_name, "wav");
    sa_free(track_name);
    return full_path;
}

/**
 * @brief Make room for samples in both buffers
 */
static int ensure_buffers(dsdpipe_sink_wav_ctx_t *ctx, size_t samples)
{
    if (ctx->sample_capacity >= samples) {
        return DSDPIPE_OK;
    }

    sa_freep(&ctx->samples);
    sa_freep(&ctx->bytes);
    ctx->sample_capacity = 0;
    ctx->samples = (int32_t *)sa_malloc(samples * sizeof(*ctx->samples));
    ctx->bytes = (uint8_t *)sa_malloc(samples * WAV_SINK_MAX_SAMPLE);
    if (!ctx->samples || !ctx->bytes) {
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }
    ctx->sample_capacity = samples;
    return DSDPIPE_OK;
}

/** @brief The number as text, empty if it is not known */
static void format_number(char text[16], int number)
{
    text[0] = '\0';
    if (number > 0) {
        snprintf(text, 16, "%d", number);
    }
}

/**
 * @brief Collect the tags of a track; texts of the album fill in for missing ones
 *
 * @param number, year Room for texts that are made from numbers
 */
static size_t collect_texts(const dsdpipe_sink_wav_ctx_t *ctx, const dsdpipe_metadata_t *track,
                            dsdpipe_wav_text_t texts[WAV_SINK_MAX_TEXTS],
                            char number[16], char year[16])
{
    const dsdpipe_metadata_t none = {0};
    size_t count = 0;

    if (!track) {
        track = &none;
    }
    format_number(number, track->track_number > 0 ? track->track_number : ctx->current_track);
    format_number(year, track->year > 0 ? track->year : ctx->year);

    texts[count++] = (dsdpipe_wav_text_t){"INAM", track->track_title};
    texts[count++] = (dsdpipe_wav_text_t){"IART", track->track_performer ? track->track_performer
                                                                         : ctx->album_artist};
    texts[count++] = (dsdpipe_wav_text_t){"IPRD", track->album_title ? track->album_title
                                                                     : ctx->album_title};
    texts[count++] = (dsdpipe_wav_text_t){"IGNR", track->genre ? track->genre : ctx->genre};
    texts[count++] = (dsdpipe_wav_text_t){"ITRK", number};
    texts[count++] = (dsdpipe_wav_text_t){"ICRD", year};
    texts[count++] = (dsdpipe_wav_text_t){"ICOP", track->album_copyright ? track->album_copyright
                                                                         : ctx->album_copyright};
    texts[count++] = (dsdpipe_wav_text_t){"ICMT", track->track_message};
    return count;
}

/*============================================================================
 * Sink Operations
 *============================================================================*/

static int wav_sink_open(void *ctx, const char *path,
                         const dsdpipe_format_t *format,
                         const dsdpipe_metadata_t *metadata)
{
    dsdpipe_sink_wav_ctx_t *wav_ctx = (dsdpipe_sink_wav_ctx_t *)ctx;

    if (!wav_ctx || !path || !format) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    /* Store base path */
    wav_ctx->base_path = dsdpipe_strdup(path);
    if (!wav_ctx->base_path) {
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }

    /* Ensure output directory exists */
    if (sa_mkdir_p(path, NULL, 0755) != 0) {
        sa_freep(&wav_ctx->base_path);
        return DSDPIPE_ERROR_FILE_CREATE;
    }

    wav_ctx->format = *format;
    /* Validate bit depth, default to 24 if not specified or invalid */
    if (wav_ctx->bit_depth != 16 && wav_ctx->bit_depth != 24 &&
        wav_ctx->bit_depth != 32) {
        wav_ctx->bit_depth = 24;
    }

    /* Store album-level metadata for use in track_start() */
    int copied = DSDPIPE_OK;
    if (metadata) {
        dsdpipe_copy_string(&copied, &wav_ctx->album_title, metadata->album_title);
        dsdpipe_copy_string(&copied, &wav_ctx->album_artist, metadata->album_artist);
        dsdpipe_copy_string(&copied, &wav_ctx->album_copyright, metadata->album_copyright);
        dsdpipe_copy_string(&copied, &wav_ctx->genre, metadata->genre);
        wav_ctx->year = metadata->year;
    }

    return copied;
}

static void wav_sink_close(void *ctx)
{
    dsdpipe_sink_wav_ctx_t *wav_ctx = (dsdpipe_sink_wav_ctx_t *)ctx;

    if (!wav_ctx) {
        return;
    }

    dsdpipe_wav_close(&wav_ctx->wav);

    sa_freep(&wav_ctx->base_path);
    sa_freep(&wav_ctx->album_title);
    sa_freep(&wav_ctx->album_artist);
    sa_freep(&wav_ctx->album_copyright);
    sa_freep(&wav_ctx->genre);

    sa_freep(&wav_ctx->samples);
    sa_freep(&wav_ctx->bytes);
    wav_ctx->sample_capacity = 0;
}

static int wav_sink_track_start(void *ctx, uint8_t track_number,
                                const dsdpipe_metadata_t *metadata)
{
    dsdpipe_sink_wav_ctx_t *wav_ctx = (dsdpipe_sink_wav_ctx_t *)ctx;

    if (!wav_ctx) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    dsdpipe_wav_close(&wav_ctx->wav);
    wav_ctx->current_track = track_number;
    wav_ctx->dither = (dsdpipe_dither_t){0};

    /* Generate unique output filename for this track */
    char *output_path = generate_track_filename(wav_ctx->base_path, metadata,
                                                wav_ctx->track_filename_format);
    if (!output_path) {
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }

    const dsdpipe_wav_format_t format = {
        .sample_rate = wav_ctx->format.sample_rate,
        .channels = wav_ctx->format.channel_count,
        .bits = (uint16_t)wav_ctx->bit_depth,
        .is_rf64 = needs_rf64(wav_ctx, metadata),
    };
    dsdpipe_wav_text_t texts[WAV_SINK_MAX_TEXTS];
    char number[16], year[16];
    const size_t text_count = collect_texts(wav_ctx, metadata, texts, number, year);

    int result = dsdpipe_wav_create(&wav_ctx->wav, output_path, &format, texts, text_count);
    sa_free(output_path);
    return result;
}

static int wav_sink_track_end(void *ctx, uint8_t track_number)
{
    dsdpipe_sink_wav_ctx_t *wav_ctx = (dsdpipe_sink_wav_ctx_t *)ctx;

    if (!wav_ctx) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    (void)track_number;

    return dsdpipe_wav_close(&wav_ctx->wav);
}

/** @brief Fast only if size is a constant */
static inline void put_low_bytes(uint8_t *out, uint32_t bits, int size)
{
    for (int i = 0; i < size; i++) {
        out[i] = (uint8_t)(bits >> (8 * i));
    }
}

/**
 * @brief Convert the samples of a buffer to the bytes of the file
 */
static void make_bytes(dsdpipe_sink_wav_ctx_t *ctx, const dsdpipe_buffer_t *pcm, size_t count)
{
    const int size = ctx->bit_depth / 8;
    uint8_t *out = ctx->bytes;

    if (size == 4) {
        for (size_t i = 0; i < count; i++, out += 4) {
            const float value = pcm->format.type == DSDPIPE_FORMAT_PCM_FLOAT64
                                    ? (float)((const double *)pcm->data)[i]
                                    : ((const float *)pcm->data)[i];
            uint32_t bits;
            memcpy(&bits, &value, sizeof(bits));
            put_low_bytes(out, bits, 4);
        }
        return;
    }

    dsdpipe_pcm_to_integers(pcm, ctx->samples, ctx->bit_depth, &ctx->dither);
    if (size == 2) {
        for (size_t i = 0; i < count; i++, out += 2) {
            put_low_bytes(out, (uint32_t)ctx->samples[i], 2);
        }
    } else {
        for (size_t i = 0; i < count; i++, out += 3) {
            put_low_bytes(out, (uint32_t)ctx->samples[i], 3);
        }
    }
}

static int wav_sink_write_frame(void *ctx, const dsdpipe_buffer_t *buffer)
{
    dsdpipe_sink_wav_ctx_t *wav_ctx = (dsdpipe_sink_wav_ctx_t *)ctx;

    if (!wav_ctx || !buffer) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }
    if (!wav_ctx->wav.file) {
        return DSDPIPE_ERROR_INVALID_STATE;
    }

    const size_t count = dsdpipe_pcm_sample_count(buffer);
    int result = ensure_buffers(wav_ctx, count);
    if (result != DSDPIPE_OK) {
        return result;
    }
    make_bytes(wav_ctx, buffer, count);
    return dsdpipe_wav_write(&wav_ctx->wav, wav_ctx->bytes, count * (wav_ctx->bit_depth / 8));
}

static int wav_sink_finalize(void *ctx)
{
    dsdpipe_sink_wav_ctx_t *wav_ctx = (dsdpipe_sink_wav_ctx_t *)ctx;

    if (!wav_ctx) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    return dsdpipe_wav_close(&wav_ctx->wav);
}

static uint32_t wav_sink_get_capabilities(void *ctx)
{
    (void)ctx;
    return DSDPIPE_SINK_CAP_PCM | DSDPIPE_SINK_CAP_METADATA;
}

static void wav_sink_destroy(void *ctx)
{
    dsdpipe_sink_wav_ctx_t *wav_ctx = (dsdpipe_sink_wav_ctx_t *)ctx;

    if (!wav_ctx) {
        return;
    }

    wav_sink_close(ctx);
    sa_free(wav_ctx);
}

/*============================================================================
 * Operations Table
 *============================================================================*/

static const dsdpipe_sink_ops_t s_wav_sink_ops = {
    .open = wav_sink_open,
    .close = wav_sink_close,
    .track_start = wav_sink_track_start,
    .track_end = wav_sink_track_end,
    .write_frame = wav_sink_write_frame,
    .finalize = wav_sink_finalize,
    .get_capabilities = wav_sink_get_capabilities,
    .destroy = wav_sink_destroy
};

/*============================================================================
 * Factory Function
 *============================================================================*/

int dsdpipe_sink_wav_create(dsdpipe_sink_t **sink,
                             const dsdpipe_sink_config_t *config)
{
    if (!sink || !config) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    dsdpipe_sink_t *new_sink = (dsdpipe_sink_t *)sa_calloc(1, sizeof(*new_sink));
    if (!new_sink) {
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }

    dsdpipe_sink_wav_ctx_t *ctx =
        (dsdpipe_sink_wav_ctx_t *)sa_calloc(1, sizeof(*ctx));
    if (!ctx) {
        sa_free(new_sink);
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }

    ctx->bit_depth = config->opts.wav.bit_depth;
    ctx->track_filename_format = config->track_filename_format;

    new_sink->type = DSDPIPE_SINK_WAV;
    new_sink->ops = &s_wav_sink_ops;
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
