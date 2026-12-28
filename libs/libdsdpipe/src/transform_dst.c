/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief DST decoder transform implementation using libdst batch decoder
 * This transform decodes DST (Direct Stream Transfer) compressed audio
 * to raw DSD (Direct Stream Digital) data using the batch decoder from libdst.
 * The batch decoder uses a thread pool internally for parallel processing.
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

#include <libdst/decoder_batch.h>
#include <libsautil/mem.h>

/** The only sample rate the DST decoder supports */
#define DST_SAMPLE_RATE 2822400

/** Frames each worker thread gets per batch: a few of the groups that are decoded together */
#define DST_FRAMES_PER_THREAD 64
#define DST_MIN_BATCH_SIZE    128

typedef struct dsdpipe_transform_dst_ctx_s {
    dst_batch_decoder_t *decoder;
    size_t frame_bytes;             /**< Decoded bytes per frame, all channels */

    /* Arguments of dst_batch_decode(), batch_size entries each */
    const uint8_t **input_data;
    size_t *input_sizes;
    uint8_t **output_data;
    size_t *output_sizes;
} dsdpipe_transform_dst_ctx_t;

/*============================================================================
 * Transform Operations
 *============================================================================*/

static int dst_transform_init(void *ctx, const dsdpipe_format_t *input_format,
                              dsdpipe_format_t *output_format, size_t *batch_size)
{
    dsdpipe_transform_dst_ctx_t *dst_ctx = (dsdpipe_transform_dst_ctx_t *)ctx;

    if (input_format->type != DSDPIPE_FORMAT_DST) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    if (input_format->sample_rate != DST_SAMPLE_RATE) {
        return DSDPIPE_ERROR_UNSUPPORTED;
    }

    /* 0 = one thread per CPU */
    dst_ctx->decoder = dst_batch_decoder_create(input_format->channel_count, 0);
    if (!dst_ctx->decoder) {
        return input_format->channel_count >= 1 && input_format->channel_count <= 6
               ? DSDPIPE_ERROR_OUT_OF_MEMORY : DSDPIPE_ERROR_UNSUPPORTED;
    }

    size_t frames = (size_t)dst_batch_decoder_thread_count(dst_ctx->decoder) *
                    DST_FRAMES_PER_THREAD;
    if (frames < DST_MIN_BATCH_SIZE) {
        frames = DST_MIN_BATCH_SIZE;
    }

    dst_ctx->input_data = (const uint8_t **)sa_calloc(frames, sizeof(*dst_ctx->input_data));
    dst_ctx->input_sizes = (size_t *)sa_calloc(frames, sizeof(*dst_ctx->input_sizes));
    dst_ctx->output_data = (uint8_t **)sa_calloc(frames, sizeof(*dst_ctx->output_data));
    dst_ctx->output_sizes = (size_t *)sa_calloc(frames, sizeof(*dst_ctx->output_sizes));
    if (!dst_ctx->input_data || !dst_ctx->input_sizes ||
        !dst_ctx->output_data || !dst_ctx->output_sizes) {
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }

    dst_ctx->frame_bytes = dsdpipe_dsd_frame_bytes(input_format);
    *batch_size = frames;

    *output_format = *input_format;
    output_format->type = DSDPIPE_FORMAT_DSD_RAW;
    return DSDPIPE_OK;
}

static int dst_transform_process_batch(void *ctx,
                                       dsdpipe_buffer_t *const *inputs,
                                       dsdpipe_buffer_t *const *outputs,
                                       size_t count)
{
    dsdpipe_transform_dst_ctx_t *dst_ctx = (dsdpipe_transform_dst_ctx_t *)ctx;

    for (size_t i = 0; i < count; i++) {
        dst_ctx->input_data[i] = inputs[i]->data;
        dst_ctx->input_sizes[i] = inputs[i]->size;
        dst_ctx->output_data[i] = outputs[i]->data;
        dst_ctx->output_sizes[i] = 0;
    }

    /* The result only repeats that some frame failed */
    (void)dst_batch_decode(dst_ctx->decoder, dst_ctx->input_data, dst_ctx->input_sizes,
                           dst_ctx->output_data, dst_ctx->output_sizes, count);

    for (size_t i = 0; i < count; i++) {
        outputs[i]->size = (dst_ctx->output_sizes[i] >= dst_ctx->frame_bytes)
                           ? dst_ctx->frame_bytes : 0;
    }

    return DSDPIPE_OK;
}

static void dst_transform_destroy(void *ctx)
{
    dsdpipe_transform_dst_ctx_t *dst_ctx = (dsdpipe_transform_dst_ctx_t *)ctx;

    if (!dst_ctx) {
        return;
    }

    if (dst_ctx->decoder) {
        dst_batch_decoder_destroy(dst_ctx->decoder);
    }

    sa_free(dst_ctx->input_data);
    sa_free(dst_ctx->input_sizes);
    sa_free(dst_ctx->output_data);
    sa_free(dst_ctx->output_sizes);
    sa_free(dst_ctx);
}

/*============================================================================
 * Operations Table
 *============================================================================*/

static const dsdpipe_transform_ops_t s_dst_transform_ops = {
    .init = dst_transform_init,
    .process_batch = dst_transform_process_batch,
    .destroy = dst_transform_destroy
};

/*============================================================================
 * Factory Function
 *============================================================================*/

int dsdpipe_transform_dst_create(dsdpipe_transform_t **transform)
{
    if (!transform) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    dsdpipe_transform_t *new_transform =
        (dsdpipe_transform_t *)sa_calloc(1, sizeof(*new_transform));
    if (!new_transform) {
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }

    dsdpipe_transform_dst_ctx_t *ctx =
        (dsdpipe_transform_dst_ctx_t *)sa_calloc(1, sizeof(*ctx));
    if (!ctx) {
        sa_free(new_transform);
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }

    new_transform->ops = &s_dst_transform_ops;
    new_transform->ctx = ctx;

    *transform = new_transform;
    return DSDPIPE_OK;
}
