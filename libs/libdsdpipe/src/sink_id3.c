/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief ID3 tag file sink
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

#include <libsautil/compat.h>
#include <libsautil/mem.h>
#include <libsautil/sa_path.h>

#include <stdio.h>
#include <stdlib.h>

typedef struct dsdpipe_sink_id3_ctx_s {
    char *path;
    bool per_track;
    dsdpipe_track_format_t name_format;
    int version;
    bool written;               /**< The single file is complete */
} dsdpipe_sink_id3_ctx_t;

static int id3_sink_open(void *ctx, const char *path,
                         const dsdpipe_format_t *format,
                         const dsdpipe_metadata_t *metadata)
{
    dsdpipe_sink_id3_ctx_t *id3_ctx = ctx;
    (void)format;
    (void)metadata;

    if (!id3_ctx || !path) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    if (id3_ctx->per_track && sa_mkdir_p(path, NULL, 0755) != 0) {
        return DSDPIPE_ERROR_FILE_CREATE;
    }

    id3_ctx->path = dsdpipe_strdup(path);
    id3_ctx->written = false;
    return id3_ctx->path ? DSDPIPE_OK : DSDPIPE_ERROR_OUT_OF_MEMORY;
}

static void id3_sink_close(void *ctx)
{
    dsdpipe_sink_id3_ctx_t *id3_ctx = ctx;

    if (id3_ctx) {
        sa_free(id3_ctx->path);
        id3_ctx->path = NULL;
    }
}

static int write_tag(const char *path, const dsdpipe_metadata_t *metadata, uint8_t track_number,
                     int version)
{
    uint8_t *data = NULL;
    size_t size = 0;
    FILE *file;
    int result = dsdpipe_id3_render_version(metadata, track_number, version, &data, &size);

    if (result != DSDPIPE_OK) {
        return result;
    }

    file = sa_fopen(path, "wb");
    if (!file) {
        result = DSDPIPE_ERROR_FILE_CREATE;
    } else {
        bool complete = fwrite(data, 1, size, file) == size;
        if (fclose(file) != 0 || !complete) {
            result = DSDPIPE_ERROR_WRITE;
        }
    }

    free(data);
    return result;
}

static int id3_sink_track_start(void *ctx, uint8_t track_number,
                                const dsdpipe_metadata_t *metadata)
{
    dsdpipe_sink_id3_ctx_t *id3_ctx = ctx;
    char *name, *path;
    int result;

    if (!id3_ctx || !id3_ctx->path || !metadata) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    if (!id3_ctx->per_track) {
        if (id3_ctx->written) {
            return DSDPIPE_OK;
        }
        id3_ctx->written = true;
        return write_tag(id3_ctx->path, metadata, track_number, id3_ctx->version);
    }

    name = dsdpipe_get_track_filename(metadata, id3_ctx->name_format);
    path = name ? sa_make_path(id3_ctx->path, NULL, name, "id3") : NULL;
    result = path ? write_tag(path, metadata, dsdpipe_number_in_album(metadata, track_number),
                              id3_ctx->version)
                  : DSDPIPE_ERROR_OUT_OF_MEMORY;

    sa_free(path);
    sa_free(name);
    return result;
}

static int id3_sink_track_end(void *ctx, uint8_t track_number)
{
    (void)ctx;
    (void)track_number;
    return DSDPIPE_OK;
}

static int id3_sink_write_frame(void *ctx, const dsdpipe_buffer_t *buffer)
{
    (void)ctx;
    (void)buffer;
    return DSDPIPE_OK;
}

static int id3_sink_finalize(void *ctx)
{
    (void)ctx;
    return DSDPIPE_OK;
}

static uint32_t id3_sink_get_capabilities(void *ctx)
{
    (void)ctx;
    return DSDPIPE_SINK_CAP_METADATA;
}

static void id3_sink_destroy(void *ctx)
{
    id3_sink_close(ctx);
    sa_free(ctx);
}

static const dsdpipe_sink_ops_t s_id3_sink_ops = {
    .open = id3_sink_open,
    .close = id3_sink_close,
    .track_start = id3_sink_track_start,
    .track_end = id3_sink_track_end,
    .write_frame = id3_sink_write_frame,
    .finalize = id3_sink_finalize,
    .get_capabilities = id3_sink_get_capabilities,
    .destroy = id3_sink_destroy
};

int dsdpipe_sink_id3_create(dsdpipe_sink_t *sink, bool per_track,
                            dsdpipe_track_format_t name_format, int version)
{
    dsdpipe_sink_id3_ctx_t *ctx;

    if (!sink) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    ctx = sa_calloc(1, sizeof(*ctx));
    if (!ctx) {
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }

    ctx->per_track = per_track;
    ctx->name_format = name_format;
    ctx->version = version;

    sink->type = DSDPIPE_SINK_ID3;
    sink->ops = &s_id3_sink_ops;
    sink->ctx = ctx;
    sink->is_open = false;

    return DSDPIPE_OK;
}
