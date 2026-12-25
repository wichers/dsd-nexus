/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Async reader thread implementation
 * Runs in a separate thread, pre-fetching frames from the source
 * to overlap I/O with decode operations.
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


#include "reader_thread.h"

#include <libsautil/log.h>
#include <libsautil/mem.h>
#include <libsautil/sa_threads.h>

#include <string.h>

struct dsdpipe_reader_thread_s {
    dsdpipe_t *pipe;
    dsdpipe_frame_queue_t *output_queue;
    uint8_t track_number;
    thrd_t thread;
    atomic_bool cancelled;
    int error;      /**< Written before EOF is signaled, read after it is seen */
};

/**
 * @brief Make a DST frame of silence, stored uncompressed
 */
static void fill_silent_dst_frame(dsdpipe_buffer_t *buffer)
{
    buffer->size = dsdpipe_dst_frame_capacity(&buffer->format);
    buffer->data[0] = 0;
    memset(buffer->data + 1, DSDPIPE_DSD_SILENCE, buffer->size - 1);
}

static int read_track(dsdpipe_reader_thread_t *reader)
{
    dsdpipe_t *pipe = reader->pipe;

    int result = pipe->source.ops->seek_track(pipe->source.ctx, reader->track_number);
    if (result != DSDPIPE_OK) {
        return result;
    }

    for (unsigned long long frame_number = 0;
         !atomic_load(&reader->cancelled) && !atomic_load(&pipe->cancelled);
         frame_number++) {
        dsdpipe_buffer_t *buffer = dsdpipe_buffer_alloc(pipe->dsd_pool);
        if (!buffer) {
            return DSDPIPE_ERROR_OUT_OF_MEMORY;
        }

        result = pipe->source.ops->read_frame(pipe->source.ctx, buffer);
        if (result == DSDPIPE_OK && buffer->size == 0) {
            if (buffer->format.type == DSDPIPE_FORMAT_DST) {
                sa_log(NULL, SA_LOG_WARNING,
                       "Track %u: empty DST frame %llu replaced with silence\n",
                       reader->track_number, frame_number);
                fill_silent_dst_frame(buffer);
            } else {
                result = DSDPIPE_ERROR_READ;
            }
        }
        if (result != DSDPIPE_OK) {
            dsdpipe_buffer_unref(buffer);
            return (result == DSDPIPE_END_OF_TRACK) ? DSDPIPE_OK : result;
        }

        if (dsdpipe_frame_queue_push(reader->output_queue, buffer) != 0) {
            dsdpipe_buffer_unref(buffer);
            break;
        }
    }

    return DSDPIPE_OK;
}

static int reader_thread_func(void *arg)
{
    dsdpipe_reader_thread_t *reader = (dsdpipe_reader_thread_t *)arg;

    reader->error = read_track(reader);
    dsdpipe_frame_queue_signal_eof(reader->output_queue);
    return 0;
}

dsdpipe_reader_thread_t *dsdpipe_reader_thread_create(
    dsdpipe_t *pipe,
    dsdpipe_frame_queue_t *output_queue,
    uint8_t track_number)
{
    dsdpipe_reader_thread_t *reader =
        (dsdpipe_reader_thread_t *)sa_calloc(1, sizeof(*reader));
    if (!reader) {
        return NULL;
    }

    reader->pipe = pipe;
    reader->output_queue = output_queue;
    reader->track_number = track_number;
    atomic_init(&reader->cancelled, false);

    if (thrd_create(&reader->thread, reader_thread_func, reader) != thrd_success) {
        sa_free(reader);
        return NULL;
    }

    return reader;
}

int dsdpipe_reader_thread_get_error(const dsdpipe_reader_thread_t *reader)
{
    return reader->error;
}

void dsdpipe_reader_thread_destroy(dsdpipe_reader_thread_t *reader)
{
    if (!reader) {
        return;
    }

    atomic_store(&reader->cancelled, true);
    dsdpipe_frame_queue_cancel(reader->output_queue);
    thrd_join(reader->thread, NULL);
    sa_free(reader);
}
