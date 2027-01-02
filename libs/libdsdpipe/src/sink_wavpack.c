/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief WavPack sink implementation using libwavpack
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
#include "track_texts.h"

#include <libsautil/compat.h>
#include <libsautil/cpu.h>
#include <libsautil/log.h>
#include <libsautil/mem.h>
#include <libsautil/sa_path.h>
#include <libsautil/sastring.h>

#include <stdio.h>
#include <string.h>

#ifdef HAVE_LIBWAVPACK

#include <wavpack.h>

/** The most that libwavpack starts */
#define WAVPACK_SINK_MAX_WORKERS 15

/** The most samples of a channel that libwavpack puts in a block of stereo audio */
#define WAVPACK_SINK_BLOCK 48000

/** Exponent of floating point samples whose full scale is 1.0 */
#define WAVPACK_SINK_FLOAT_EXPONENT 127

typedef struct dsdpipe_sink_wavpack_ctx_s {
    /* Configuration */
    dsdpipe_wavpack_audio_t audio;
    dsdpipe_sink_names_t names;     /**< Of the files */

    char *base_path;
    dsdpipe_format_t format;        /**< Of the frames to write */
    int worker_count;               /**< Threads that encode together with the calling one */

    /* Current track */
    WavpackContext *encoder;        /**< NULL without a track */
    bool is_started;                /**< Whether the encoder got audio */
    FILE *file;
    uint8_t *first_block;           /**< Written again with the length of the track */
    size_t first_block_size;

    int32_t *samples;               /**< Of all channels, not encoded yet */
    size_t sample_count;
    size_t sample_capacity;
} dsdpipe_sink_wavpack_ctx_t;

/*============================================================================
 * Encoder
 *============================================================================*/

/** Receives the blocks and the tag from libwavpack; returns 0 on failure */
static int write_block(void *id, void *data, int32_t size)
{
    dsdpipe_sink_wavpack_ctx_t *ctx = (dsdpipe_sink_wavpack_ctx_t *)id;

    if (!ctx->first_block) {
        ctx->first_block = (uint8_t *)sa_malloc((size_t)size);
        if (!ctx->first_block) {
            return 0;
        }
        memcpy(ctx->first_block, data, (size_t)size);
        ctx->first_block_size = (size_t)size;
    }
    return fwrite(data, 1, (size_t)size, ctx->file) == (size_t)size;
}

/** Without known speakers, WavPack does not use what the channels have in common */
static uint32_t get_channel_mask(uint16_t channels)
{
    switch (channels) {
    case 1:  return 0x04;
    case 2:  return 0x03;
    default: return dsdpipe_speaker_mask(channels);
    }
}

static int get_worker_count(void)
{
    const int count = sa_cpu_count() - 1;

    if (count < 0) {
        return 0;
    }
    return count < WAVPACK_SINK_MAX_WORKERS ? count : WAVPACK_SINK_MAX_WORKERS;
}

static bool configure_encoder(const dsdpipe_sink_wavpack_ctx_t *ctx)
{
    const bool is_float = ctx->audio == DSDPIPE_WAVPACK_FLOAT;
    WavpackConfig config = {0};

    config.num_channels = ctx->format.channel_count;
    config.channel_mask = (int32_t)get_channel_mask(ctx->format.channel_count);
    config.worker_threads = ctx->worker_count;
    if (is_float) {
        config.bytes_per_sample = 4;
        config.bits_per_sample = 32;
        config.float_norm_exp = WAVPACK_SINK_FLOAT_EXPONENT;
        config.sample_rate = (int32_t)ctx->format.sample_rate;
    } else {
        /* A sample is a byte with 8 DSD samples of one channel */
        config.bytes_per_sample = 1;
        config.bits_per_sample = 8;
        config.qmode = QMODE_DSD_MSB_FIRST;
        config.sample_rate = (int32_t)(ctx->format.sample_rate / 8);
        config.flags = ctx->audio == DSDPIPE_WAVPACK_DSD ? CONFIG_HIGH_FLAG : 0;
        /* What the programs of WavPack unpack it to */
        WavpackSetFileInformation(ctx->encoder, (char *)"dff", WP_FORMAT_DFF);
    }

    /* The length is not known before the end */
    return WavpackSetConfiguration64(ctx->encoder, &config, -1, NULL);
}

static bool encode_samples(dsdpipe_sink_wavpack_ctx_t *ctx)
{
    const uint32_t count = (uint32_t)(ctx->sample_count / ctx->format.channel_count);

    if (count == 0) {
        return true;
    }
    /* Not earlier: WavpackCloseFile() can wait forever for threads that got no audio */
    if (!ctx->is_started) {
        ctx->is_started = true;
        if (!WavpackPackInit(ctx->encoder)) {
            return false;
        }
    }
    ctx->sample_count = 0;
    return WavpackPackSamples(ctx->encoder, ctx->samples, count);
}

/** @brief Write the last blocks, and the length into the first one */
static bool complete_audio(dsdpipe_sink_wavpack_ctx_t *ctx)
{
    if (!encode_samples(ctx)) {
        return false;
    }
    if (!ctx->is_started) {
        return true;
    }
    if (!WavpackFlushSamples(ctx->encoder)) {
        return false;
    }
    WavpackUpdateNumSamples(ctx->encoder, ctx->first_block);
    return sa_fseek64(ctx->file, 0, SEEK_SET) == 0 &&
           fwrite(ctx->first_block, 1, ctx->first_block_size, ctx->file) ==
               ctx->first_block_size &&
           sa_fseek64(ctx->file, 0, SEEK_END) == 0;
}

static int close_track(dsdpipe_sink_wavpack_ctx_t *ctx)
{
    int result = DSDPIPE_OK;

    if (ctx->encoder) {
        if (ctx->file && (!complete_audio(ctx) || !WavpackWriteTag(ctx->encoder))) {
            result = DSDPIPE_ERROR_FILE_WRITE;
        }
        WavpackCloseFile(ctx->encoder);
        ctx->encoder = NULL;
    }
    if (ctx->file) {
        dsdpipe_keep_error(&result, dsdpipe_close_written_file(ctx->file));
        ctx->file = NULL;
    }
    sa_freep(&ctx->first_block);
    ctx->sample_count = 0;
    ctx->is_started = false;
    return result;
}

/*============================================================================
 * APEv2 tag
 *============================================================================*/

/** @brief Name in an APEv2 tag of a text with a name of Vorbis comments */
static const char *get_ape_name(const char *name)
{
    static const char *const names[][2] = {
        {"ALBUMARTIST", "Album Artist"},
        {"DATE", "Year"},
        {"TRACKNUMBER", "Track"},
        {"DISCNUMBER", "Disc"},
        {"ALBUM", "Album"},
        {"ARTIST", "Artist"},
        {"TITLE", "Title"},
        {"GENRE", "Genre"},
        {"COMPOSER", "Composer"},
        {"ARRANGER", "Arranger"},
        {"LYRICIST", "Lyricist"},
        {"PUBLISHER", "Publisher"},
        {"COPYRIGHT", "Copyright"},
        {"COMMENT", "Comment"},
    };

    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        if (sa_strcasecmp(name, names[i][0]) == 0) {
            return names[i][1];
        }
    }
    return name;
}

/** @brief Rules of the APEv2 specification for the name of an item */
static bool is_ape_name(const char *name)
{
    static const char *const forbidden[] = {"ID3", "TAG", "OggS", "MP+"};
    const size_t length = strlen(name);

    if (length < 2 || length > 255) {
        return false;
    }
    for (size_t i = 0; i < length; i++) {
        if (name[i] < 0x20 || name[i] > 0x7E) {
            return false;
        }
    }
    for (size_t i = 0; i < sizeof(forbidden) / sizeof(forbidden[0]); i++) {
        if (sa_strcasecmp(name, forbidden[i]) == 0) {
            return false;
        }
    }
    return true;
}

static void add_track_text(void *ctx, const char *name, const char *value)
{
    const dsdpipe_sink_wavpack_ctx_t *wavpack_ctx = (const dsdpipe_sink_wavpack_ctx_t *)ctx;
    const char *ape_name = get_ape_name(name);

    /* ReplayGain values of the source are wrong for PCM, which has another volume */
    if (wavpack_ctx->audio == DSDPIPE_WAVPACK_FLOAT &&
        sa_stristart(name, "REPLAYGAIN_", NULL)) {
        return;
    }
    if (!is_ape_name(ape_name) || WavpackGetTagItem(wavpack_ctx->encoder, ape_name, NULL, 0) > 0) {
        return;
    }
    if (!WavpackAppendTagItem(wavpack_ctx->encoder, ape_name, value, (int)strlen(value))) {
        sa_log(NULL, SA_LOG_WARNING, "The %s tag is too long and is left out\n", ape_name);
    }
}

/** @brief Add the front cover: a file name, a zero byte and the image */
static int add_cover(WavpackContext *encoder, const dsdpipe_picture_t *picture)
{
    const char *name = strcmp(picture->mime_type, "image/png") == 0 ? "cover.png" : "cover.jpg";
    const size_t name_size = strlen(name) + 1;
    char *item = (char *)sa_malloc(name_size + picture->size);

    if (!item) {
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }
    memcpy(item, name, name_size);
    memcpy(item + name_size, picture->data, picture->size);
    if (!WavpackAppendBinaryTagItem(encoder, "Cover Art (Front)", item,
                                    (int)(name_size + picture->size))) {
        sa_log(NULL, SA_LOG_WARNING, "The cover is too large for a WavPack file and is left out\n");
    }
    sa_free(item);
    return DSDPIPE_OK;
}

/*============================================================================
 * Sink Operations
 *============================================================================*/

static int wavpack_sink_open(void *ctx, const char *path, const dsdpipe_format_t *format,
                             const dsdpipe_metadata_t *metadata)
{
    dsdpipe_sink_wavpack_ctx_t *wavpack_ctx = (dsdpipe_sink_wavpack_ctx_t *)ctx;

    (void)metadata;  /* The metadata of each track includes that of the album */

    if (!wavpack_ctx || !path || !format) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }
    wavpack_ctx->format = *format;
    wavpack_ctx->base_path = dsdpipe_strdup(path);
    wavpack_ctx->worker_count = get_worker_count();
    /* The threads only share mono and stereo audio if they get several blocks at a time */
    wavpack_ctx->sample_capacity = (size_t)(wavpack_ctx->worker_count + 1) * WAVPACK_SINK_BLOCK *
                                   format->channel_count;
    wavpack_ctx->samples = (int32_t *)sa_malloc(sizeof(int32_t) * wavpack_ctx->sample_capacity);
    if (!wavpack_ctx->base_path || !wavpack_ctx->samples) {
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }
    return sa_mkdir_p(path, NULL, 0755) == 0 ? DSDPIPE_OK : DSDPIPE_ERROR_FILE_CREATE;
}

static void wavpack_sink_close(void *ctx)
{
    dsdpipe_sink_wavpack_ctx_t *wavpack_ctx = (dsdpipe_sink_wavpack_ctx_t *)ctx;

    if (!wavpack_ctx) {
        return;
    }
    close_track(wavpack_ctx);
    sa_freep(&wavpack_ctx->base_path);
    sa_freep(&wavpack_ctx->samples);
}

static int wavpack_sink_track_start(void *ctx, uint8_t track_number,
                                    const dsdpipe_metadata_t *metadata)
{
    dsdpipe_sink_wavpack_ctx_t *wavpack_ctx = (dsdpipe_sink_wavpack_ctx_t *)ctx;

    if (!wavpack_ctx) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }
    close_track(wavpack_ctx);

    char *path = dsdpipe_make_sink_path(wavpack_ctx->base_path, &wavpack_ctx->names, metadata,
                                        "wv");
    if (!path) {
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }
    wavpack_ctx->file = sa_fopen(path, "wb");
    sa_free(path);
    if (!wavpack_ctx->file) {
        return DSDPIPE_ERROR_FILE_CREATE;
    }

    wavpack_ctx->encoder = WavpackOpenFileOutput(write_block, wavpack_ctx, NULL);
    if (!wavpack_ctx->encoder) {
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }
    if (!configure_encoder(wavpack_ctx)) {
        sa_log(NULL, SA_LOG_ERROR, "WavPack: %s\n",
               WavpackGetErrorMessage(wavpack_ctx->encoder));
        return DSDPIPE_ERROR_UNSUPPORTED;
    }

    if (metadata) {
        dsdpipe_enumerate_track_texts(metadata, track_number, wavpack_ctx, add_track_text);
        if (metadata->picture.data) {
            return add_cover(wavpack_ctx->encoder, &metadata->picture);
        }
    }
    return DSDPIPE_OK;
}

static int wavpack_sink_track_end(void *ctx, uint8_t track_number)
{
    (void)track_number;
    return ctx ? close_track((dsdpipe_sink_wavpack_ctx_t *)ctx) : DSDPIPE_ERROR_INVALID_ARG;
}

/** libwavpack takes DSD as one byte in each integer, and floating point samples as their bits */
static void copy_samples(int32_t *out, const dsdpipe_buffer_t *buffer, size_t first, size_t count)
{
    switch (buffer->format.type) {
    case DSDPIPE_FORMAT_PCM_FLOAT32:
        memcpy(out, (const float *)buffer->data + first, count * sizeof(*out));
        break;
    case DSDPIPE_FORMAT_PCM_FLOAT64:
        for (size_t i = 0; i < count; i++) {
            const float value = (float)((const double *)buffer->data)[first + i];
            memcpy(&out[i], &value, sizeof(value));
        }
        break;
    default:
        for (size_t i = 0; i < count; i++) {
            out[i] = buffer->data[first + i];
        }
    }
}

static int wavpack_sink_write_frame(void *ctx, const dsdpipe_buffer_t *buffer)
{
    dsdpipe_sink_wavpack_ctx_t *wavpack_ctx = (dsdpipe_sink_wavpack_ctx_t *)ctx;

    if (!wavpack_ctx || !buffer) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }
    if (!wavpack_ctx->encoder) {
        return DSDPIPE_ERROR_INVALID_STATE;
    }

    const size_t size = wavpack_ctx->audio == DSDPIPE_WAVPACK_FLOAT
                            ? dsdpipe_pcm_sample_count(buffer) : buffer->size;
    size_t done = 0;

    while (done < size) {
        const size_t room = wavpack_ctx->sample_capacity - wavpack_ctx->sample_count;
        const size_t count = size - done < room ? size - done : room;

        copy_samples(wavpack_ctx->samples + wavpack_ctx->sample_count, buffer, done, count);
        wavpack_ctx->sample_count += count;
        done += count;
        if (wavpack_ctx->sample_count == wavpack_ctx->sample_capacity &&
            !encode_samples(wavpack_ctx)) {
            return DSDPIPE_ERROR_FILE_WRITE;
        }
    }
    return DSDPIPE_OK;
}

static int wavpack_sink_finalize(void *ctx)
{
    return ctx ? close_track((dsdpipe_sink_wavpack_ctx_t *)ctx) : DSDPIPE_ERROR_INVALID_ARG;
}

static uint32_t wavpack_sink_get_capabilities(void *ctx)
{
    const dsdpipe_sink_wavpack_ctx_t *wavpack_ctx = (const dsdpipe_sink_wavpack_ctx_t *)ctx;

    return DSDPIPE_SINK_CAP_METADATA | (wavpack_ctx->audio == DSDPIPE_WAVPACK_FLOAT
                                            ? DSDPIPE_SINK_CAP_PCM : DSDPIPE_SINK_CAP_DSD);
}

static void wavpack_sink_destroy(void *ctx)
{
    wavpack_sink_close(ctx);
    sa_free(ctx);
}

static const dsdpipe_sink_ops_t s_wavpack_sink_ops = {
    .open = wavpack_sink_open,
    .close = wavpack_sink_close,
    .track_start = wavpack_sink_track_start,
    .track_end = wavpack_sink_track_end,
    .write_frame = wavpack_sink_write_frame,
    .finalize = wavpack_sink_finalize,
    .get_capabilities = wavpack_sink_get_capabilities,
    .destroy = wavpack_sink_destroy
};

#endif /* HAVE_LIBWAVPACK */

int dsdpipe_sink_wavpack_create(dsdpipe_sink_t **sink, const dsdpipe_sink_config_t *config)
{
#ifndef HAVE_LIBWAVPACK
    (void)sink;
    (void)config;
    return DSDPIPE_ERROR_WAVPACK_UNAVAILABLE;
#else
    if (!sink || !config) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    dsdpipe_sink_t *new_sink = (dsdpipe_sink_t *)sa_calloc(1, sizeof(*new_sink));
    dsdpipe_sink_wavpack_ctx_t *ctx = (dsdpipe_sink_wavpack_ctx_t *)sa_calloc(1, sizeof(*ctx));
    char *path = dsdpipe_strdup(config->path);
    if (!new_sink || !ctx || !path) {
        sa_free(new_sink);
        sa_free(ctx);
        sa_free(path);
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }

    ctx->audio = config->opts.wavpack.audio;
    ctx->names = config->names;

    new_sink->type = DSDPIPE_SINK_WAVPACK;
    new_sink->ops = &s_wavpack_sink_ops;
    new_sink->ctx = ctx;
    new_sink->config = *config;
    new_sink->config.path = path;

    *sink = new_sink;
    return DSDPIPE_OK;
#endif
}
