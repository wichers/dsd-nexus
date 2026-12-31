/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief DSD to PCM conversion transform implementation using libdsdpcm
 * This transform converts DSD (Direct Stream Digital) audio data to PCM
 * (Pulse Code Modulation) using the libdsdpcm library. It supports multiple
 * quality modes and both 32-bit and 64-bit floating point precision.
 * Quality mapping:
 * - DSDPIPE_PCM_QUALITY_FAST   -> DSDPCM_CONV_DIRECT (30kHz lowpass)
 * - DSDPIPE_PCM_QUALITY_NORMAL -> DSDPCM_CONV_MULTISTAGE (best quality)
 * - DSDPIPE_PCM_QUALITY_HIGH   -> DSDPCM_CONV_MULTISTAGE with FP64
 * A filter of the user (DSDPCM_CONV_USER) takes the place of all three.
 *
 * The output of the filters is late. Every track starts with the frame in front
 * of it, which fills the filters, and ends with the one behind it. That way it
 * is in time and has the same samples alone as between its neighbours.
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

#include <string.h>

#include <libdsdpcm/dsdpcm.h>
#include <libsautil/mem.h>

/** Ratio of the DSD rate to the default PCM rate (DSD64 to 88200 Hz) */
#define DSD2PCM_DEFAULT_DECIMATION 32

typedef struct dsdpipe_transform_dsd2pcm_ctx_s {
    dsdpcm_decoder_t *decoder;

    /* Configuration */
    dsdpipe_pcm_quality_t quality;
    bool use_fp64;
    int pcm_sample_rate;            /**< Requested output rate, 0 = default */
    const dsdpcm_fir_t *filter;     /**< NULL for the filter of the quality */

    /* Set by init */
    dsdpipe_format_t input_format;
    dsdpipe_format_t output_format;
    size_t dsd_frame_bytes;         /**< Input bytes per frame, all channels */
    size_t pcm_frame_bytes;         /**< Output bytes per frame, all channels */
    size_t delay_bytes;             /**< Delay of the filters in output bytes, at most a frame */

    /* Current track */
    size_t skip_bytes;              /**< Output that is still to be dropped */
    uint64_t track_dsd_bytes;
    uint64_t track_pcm_bytes;       /**< Output so far */

    /* Input of a batch in one piece, after what was left of a frame by the
     * previous one: the converter takes whole frames only */
    uint8_t *dsd;
    size_t dsd_size;
    size_t dsd_capacity;
    uint8_t *pcm;                   /**< Output of a batch */
} dsdpipe_transform_dsd2pcm_ctx_t;

/*============================================================================
 * Helper: Map quality to conversion type
 *============================================================================*/

static dsdpcm_conv_type_t quality_to_conv_type(dsdpipe_pcm_quality_t quality)
{
    switch (quality) {
        case DSDPIPE_PCM_QUALITY_FAST:
            return DSDPCM_CONV_DIRECT;
        case DSDPIPE_PCM_QUALITY_NORMAL:
        case DSDPIPE_PCM_QUALITY_HIGH:
        default:
            return DSDPCM_CONV_MULTISTAGE;
    }
}

/** @brief Bytes of one sample of all channels */
static size_t pcm_sample_bytes(const dsdpipe_transform_dsd2pcm_ctx_t *ctx)
{
    return ctx->output_format.channel_count * (ctx->output_format.bits_per_sample / 8);
}

/*============================================================================
 * Transform Operations
 *============================================================================*/

static int dsd2pcm_transform_init(void *ctx, const dsdpipe_format_t *input_format,
                                  dsdpipe_format_t *output_format, size_t *batch_size)
{
    dsdpipe_transform_dsd2pcm_ctx_t *dsd2pcm_ctx =
        (dsdpipe_transform_dsd2pcm_ctx_t *)ctx;

    if (input_format->type != DSDPIPE_FORMAT_DSD_RAW) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    uint32_t pcm_rate = (dsd2pcm_ctx->pcm_sample_rate != 0)
                        ? (uint32_t)dsd2pcm_ctx->pcm_sample_rate
                        : input_format->sample_rate / DSD2PCM_DEFAULT_DECIMATION;

    dsd2pcm_ctx->decoder = dsdpcm_create();
    if (!dsd2pcm_ctx->decoder) {
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }

    int ret = dsdpcm_init(dsd2pcm_ctx->decoder,
                          input_format->channel_count,
                          input_format->frame_rate,
                          input_format->sample_rate,
                          pcm_rate,
                          dsd2pcm_ctx->filter ? DSDPCM_CONV_USER
                                              : quality_to_conv_type(dsd2pcm_ctx->quality),
                          dsd2pcm_ctx->use_fp64 ? DSDPCM_PRECISION_FP64
                                                : DSDPCM_PRECISION_FP32,
                          dsd2pcm_ctx->filter);
    if (ret == DSDPCM_ERR_UNSUPPORTED) {
        return DSDPIPE_ERROR_UNSUPPORTED;
    }
    if (ret == DSDPCM_ERR_ALLOC_FAILED) {
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }
    if (ret != DSDPCM_OK) {
        return DSDPIPE_ERROR_PCM_CONVERT;
    }

    dsd2pcm_ctx->input_format = *input_format;
    dsd2pcm_ctx->output_format.type = dsd2pcm_ctx->use_fp64
                                      ? DSDPIPE_FORMAT_PCM_FLOAT64
                                      : DSDPIPE_FORMAT_PCM_FLOAT32;
    dsd2pcm_ctx->output_format.sample_rate = pcm_rate;
    dsd2pcm_ctx->output_format.channel_count = input_format->channel_count;
    dsd2pcm_ctx->output_format.bits_per_sample = dsd2pcm_ctx->use_fp64 ? 64 : 32;
    dsd2pcm_ctx->output_format.frame_rate = input_format->frame_rate;

    dsd2pcm_ctx->dsd_frame_bytes = dsdpipe_dsd_frame_bytes(input_format);
    dsd2pcm_ctx->pcm_frame_bytes = dsdpipe_pcm_frame_bytes(&dsd2pcm_ctx->output_format);

    double delay = 0.0;
    if (dsdpcm_get_delay(dsd2pcm_ctx->decoder, &delay) != DSDPCM_OK) {
        return DSDPIPE_ERROR_PCM_CONVERT;
    }
    /* The converter has read all the audio of a sample when it returns that sample, so the
     * first one belongs to the time of the second. The rest is rounded. */
    delay = delay > 1.0 ? delay - 1.0 : 0.0;
    dsd2pcm_ctx->delay_bytes = (size_t)(delay + 0.5) * pcm_sample_bytes(dsd2pcm_ctx);
    if (dsd2pcm_ctx->delay_bytes > dsd2pcm_ctx->pcm_frame_bytes) {
        return DSDPIPE_ERROR_UNSUPPORTED;
    }

    dsd2pcm_ctx->dsd_capacity = (DSDPIPE_STEP_SIZE + 1) * dsd2pcm_ctx->dsd_frame_bytes;
    dsd2pcm_ctx->dsd = (uint8_t *)sa_malloc(dsd2pcm_ctx->dsd_capacity);
    dsd2pcm_ctx->pcm = (uint8_t *)sa_malloc((DSDPIPE_STEP_SIZE + 1) * dsd2pcm_ctx->pcm_frame_bytes);
    if (!dsd2pcm_ctx->dsd || !dsd2pcm_ctx->pcm) {
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }

    *output_format = dsd2pcm_ctx->output_format;
    *batch_size = DSDPIPE_STEP_SIZE;
    return DSDPIPE_OK;
}

/**
 * @brief Convert the first frames of ctx->dsd to ctx->pcm
 */
static int convert_frames(dsdpipe_transform_dsd2pcm_ctx_t *ctx, size_t frames)
{
    const size_t size = frames * ctx->dsd_frame_bytes;
    size_t samples = 0;
    int ret = ctx->use_fp64
              ? dsdpcm_convert_fp64(ctx->decoder, ctx->dsd, size,
                                    (dsdpcm_sample64_t *)ctx->pcm, &samples)
              : dsdpcm_convert_fp32(ctx->decoder, ctx->dsd, size,
                                    (dsdpcm_sample32_t *)ctx->pcm, &samples);

    return ret == DSDPCM_OK ? DSDPIPE_OK : DSDPIPE_ERROR_PCM_CONVERT;
}

static int dsd2pcm_transform_start_track(void *ctx, const dsdpipe_buffer_t *before)
{
    dsdpipe_transform_dsd2pcm_ctx_t *dsd2pcm_ctx =
        (dsdpipe_transform_dsd2pcm_ctx_t *)ctx;

    if (before->size != dsd2pcm_ctx->dsd_frame_bytes) {
        return DSDPIPE_ERROR_INTERNAL;
    }
    memcpy(dsd2pcm_ctx->dsd, before->data, before->size);

    dsd2pcm_ctx->dsd_size = 0;
    dsd2pcm_ctx->skip_bytes = dsd2pcm_ctx->delay_bytes;
    dsd2pcm_ctx->track_dsd_bytes = 0;
    dsd2pcm_ctx->track_pcm_bytes = 0;
    return convert_frames(dsd2pcm_ctx, 1);
}

static int dsd2pcm_transform_process_batch(void *ctx,
                                           dsdpipe_buffer_t *const *inputs,
                                           dsdpipe_buffer_t *const *outputs,
                                           size_t count)
{
    dsdpipe_transform_dsd2pcm_ctx_t *dsd2pcm_ctx =
        (dsdpipe_transform_dsd2pcm_ctx_t *)ctx;
    const size_t frame_bytes = dsd2pcm_ctx->dsd_frame_bytes;
    size_t frames = 0;

    /* An output gets the frames that its input completes */
    for (size_t i = 0; i < count; i++) {
        if (inputs[i]->size > dsd2pcm_ctx->dsd_capacity - dsd2pcm_ctx->dsd_size) {
            return DSDPIPE_ERROR_INTERNAL;
        }
        memcpy(dsd2pcm_ctx->dsd + dsd2pcm_ctx->dsd_size, inputs[i]->data, inputs[i]->size);
        dsd2pcm_ctx->dsd_size += inputs[i]->size;
        dsd2pcm_ctx->track_dsd_bytes += inputs[i]->size;

        size_t complete = dsd2pcm_ctx->dsd_size / frame_bytes;
        outputs[i]->size = (complete - frames) * dsd2pcm_ctx->pcm_frame_bytes;
        if (outputs[i]->size > outputs[i]->capacity) {
            return DSDPIPE_ERROR_INTERNAL;
        }
        frames = complete;
    }

    int result = convert_frames(dsd2pcm_ctx, frames);
    if (result != DSDPIPE_OK) {
        return result;
    }

    const uint8_t *pcm = dsd2pcm_ctx->pcm;
    for (size_t i = 0; i < count; i++) {
        if (outputs[i]->size > 0) {
            outputs[i]->size -= dsd2pcm_ctx->skip_bytes;
            pcm += dsd2pcm_ctx->skip_bytes;
            dsd2pcm_ctx->skip_bytes = 0;
        }
        memcpy(outputs[i]->data, pcm, outputs[i]->size);
        pcm += outputs[i]->size;
        dsd2pcm_ctx->track_pcm_bytes += outputs[i]->size;
    }

    dsd2pcm_ctx->dsd_size -= frames * frame_bytes;
    memmove(dsd2pcm_ctx->dsd, dsd2pcm_ctx->dsd + frames * frame_bytes, dsd2pcm_ctx->dsd_size);
    return DSDPIPE_OK;
}

static int dsd2pcm_transform_end_track(void *ctx, const dsdpipe_buffer_t *after,
                                       dsdpipe_buffer_t *output)
{
    dsdpipe_transform_dsd2pcm_ctx_t *dsd2pcm_ctx =
        (dsdpipe_transform_dsd2pcm_ctx_t *)ctx;
    const uint32_t dsd_rate = dsd2pcm_ctx->input_format.sample_rate;
    const uint32_t pcm_rate = dsd2pcm_ctx->output_format.sample_rate;
    const size_t frame_bytes = dsd2pcm_ctx->dsd_frame_bytes;

    if (after->size != frame_bytes) {
        return DSDPIPE_ERROR_INTERNAL;
    }

    /* The audio behind a track follows on a partial frame at its end */
    const size_t frames = dsd2pcm_ctx->dsd_size > 0 ? 2 : 1;
    const size_t size = dsd2pcm_ctx->dsd_size + frame_bytes;
    memcpy(dsd2pcm_ctx->dsd + dsd2pcm_ctx->dsd_size, after->data, frame_bytes);
    memset(dsd2pcm_ctx->dsd + size, DSDPIPE_DSD_SILENCE, frames * frame_bytes - size);
    dsd2pcm_ctx->dsd_size = 0;

    int result = convert_frames(dsd2pcm_ctx, frames);
    if (result != DSDPIPE_OK) {
        return result;
    }

    const uint64_t dsd_samples = dsd2pcm_ctx->track_dsd_bytes /
                                 dsd2pcm_ctx->input_format.channel_count * 8;
    const uint64_t pcm_samples = (dsd_samples * pcm_rate + dsd_rate - 1) / dsd_rate;
    output->data = dsd2pcm_ctx->pcm + dsd2pcm_ctx->skip_bytes;
    output->size = (size_t)(pcm_samples * pcm_sample_bytes(dsd2pcm_ctx) -
                            dsd2pcm_ctx->track_pcm_bytes);
    output->capacity = output->size;
    output->format = dsd2pcm_ctx->output_format;
    return DSDPIPE_OK;
}

static void dsd2pcm_transform_destroy(void *ctx)
{
    dsdpipe_transform_dsd2pcm_ctx_t *dsd2pcm_ctx =
        (dsdpipe_transform_dsd2pcm_ctx_t *)ctx;

    if (!dsd2pcm_ctx) {
        return;
    }

    dsdpcm_destroy(dsd2pcm_ctx->decoder);
    sa_free(dsd2pcm_ctx->dsd);
    sa_free(dsd2pcm_ctx->pcm);
    sa_free(dsd2pcm_ctx);
}

/*============================================================================
 * Operations Table
 *============================================================================*/

static const dsdpipe_transform_ops_t s_dsd2pcm_transform_ops = {
    .init = dsd2pcm_transform_init,
    .process_batch = dsd2pcm_transform_process_batch,
    .start_track = dsd2pcm_transform_start_track,
    .end_track = dsd2pcm_transform_end_track,
    .destroy = dsd2pcm_transform_destroy
};

/*============================================================================
 * Factory Function
 *============================================================================*/

int dsdpipe_transform_dsd2pcm_create(dsdpipe_transform_t **transform,
                                      dsdpipe_pcm_quality_t quality,
                                      bool use_fp64,
                                      int pcm_sample_rate,
                                      const dsdpcm_fir_t *filter)
{
    if (!transform) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    /* Validate quality parameter */
    if (quality < DSDPIPE_PCM_QUALITY_FAST || quality > DSDPIPE_PCM_QUALITY_HIGH) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    /* Validate sample rate if specified */
    if (pcm_sample_rate < 0) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    dsdpipe_transform_t *new_transform =
        (dsdpipe_transform_t *)sa_calloc(1, sizeof(*new_transform));
    if (!new_transform) {
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }

    dsdpipe_transform_dsd2pcm_ctx_t *ctx =
        (dsdpipe_transform_dsd2pcm_ctx_t *)sa_calloc(1, sizeof(*ctx));
    if (!ctx) {
        sa_free(new_transform);
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }

    /* Store configuration */
    ctx->quality = quality;
    ctx->use_fp64 = use_fp64 || quality == DSDPIPE_PCM_QUALITY_HIGH;
    ctx->pcm_sample_rate = pcm_sample_rate;
    ctx->filter = filter;

    new_transform->ops = &s_dsd2pcm_transform_ops;
    new_transform->ctx = ctx;

    *transform = new_transform;
    return DSDPIPE_OK;
}
