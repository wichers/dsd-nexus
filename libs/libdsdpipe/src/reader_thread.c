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
#include "disc_log.h"

#include <libsautil/log.h>
#include <libsautil/mem.h>
#include <libsautil/sa_threads.h>

#include <string.h>

struct dsdpipe_reader_thread_s {
    dsdpipe_t *pipe;
    dsdpipe_frame_queue_t *output_queue;
    uint8_t track_number;
    thrd_t thread;
    int error;      /**< Written before EOF is signaled, read after it is seen */
};

void dsdpipe_fill_silent_frame(dsdpipe_buffer_t *buffer)
{
    buffer->size = dsdpipe_dsd_frame_bytes(&buffer->format);
    memset(buffer->data, DSDPIPE_DSD_SILENCE, buffer->size);
    if (buffer->format.type == DSDPIPE_FORMAT_DST) {
        buffer->data[buffer->size++] = DSDPIPE_DSD_SILENCE;
        buffer->data[0] = 0;
    }
}

int dsdpipe_read_outside_frame(dsdpipe_t *pipe, dsdpipe_frame_role_t role,
                               dsdpipe_buffer_t **frame)
{
    const dsdpipe_source_t *source = &pipe->source;
    dsdpipe_buffer_t *buffer = dsdpipe_buffer_alloc(pipe->dsd_pool);
    if (!buffer) {
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }

    buffer->size = 0;
    if (source->ops->read_outside) {
        int result = source->ops->read_outside(source->ctx, role, buffer);
        if (result != DSDPIPE_OK) {
            dsdpipe_buffer_unref(buffer);
            return result;
        }
    }

    buffer->format = source->format;
    buffer->role = role;
    if (buffer->size == 0 || (source->format.type != DSDPIPE_FORMAT_DST &&
                              buffer->size != dsdpipe_dsd_frame_bytes(&source->format))) {
        dsdpipe_fill_silent_frame(buffer);
    }
    *frame = buffer;
    return DSDPIPE_OK;
}

/**
 * @brief Pass on the frame in front of the track or behind it
 */
static int read_outside(dsdpipe_reader_thread_t *reader, dsdpipe_frame_role_t role)
{
    dsdpipe_buffer_t *buffer = NULL;
    int result = dsdpipe_read_outside_frame(reader->pipe, role, &buffer);

    if (result == DSDPIPE_OK && dsdpipe_frame_queue_push(reader->output_queue, buffer) != 0) {
        dsdpipe_buffer_unref(buffer);
    }
    return result;
}

static int read_track(dsdpipe_reader_thread_t *reader)
{
    dsdpipe_t *pipe = reader->pipe;

    int result = pipe->source.ops->seek_track(pipe->source.ctx, reader->track_number);
    if (result == DSDPIPE_OK && pipe->dsd2pcm) {
        result = read_outside(reader, DSDPIPE_FRAME_BEFORE);
    }
    if (result != DSDPIPE_OK) {
        return result;
    }

    dsdpipe_damage_t *unreadable = &pipe->track_log->unreadable;
    uint64_t frames = 0;
    while (!atomic_load(&pipe->reader_stopped) && !atomic_load(&pipe->cancelled)) {
        dsdpipe_buffer_t *buffer = dsdpipe_buffer_alloc(pipe->dsd_pool);
        if (!buffer) {
            return DSDPIPE_ERROR_OUT_OF_MEMORY;
        }

        result = pipe->source.ops->read_frame(pipe->source.ctx, buffer);
        if (result != DSDPIPE_OK) {
            dsdpipe_buffer_unref(buffer);
            break;
        }

        if (buffer->size == 0) {
            dsdpipe_fill_silent_frame(buffer);
            dsdpipe_damage_add(unreadable, frames);
        }
        frames++;

        if (dsdpipe_frame_queue_push(reader->output_queue, buffer) != 0) {
            dsdpipe_buffer_unref(buffer);
            break;
        }
    }

    if (unreadable->frames > 0) {
        sa_log(NULL, SA_LOG_WARNING,
               "Track %u: %llu of %llu frames cannot be read and are silent, the first is frame %llu\n",
               reader->track_number, (unsigned long long)unreadable->frames,
               (unsigned long long)frames, (unsigned long long)unreadable->first_frames[0]);
        /* Not a damaged spot but a source that is gone */
        if (result == DSDPIPE_END_OF_TRACK && unreadable->frames == frames) {
            return DSDPIPE_ERROR_READ;
        }
    }
    if (atomic_load(&pipe->cancelled)) {
        return DSDPIPE_OK;      /* Also ends a read that waits, which is no error then */
    }
    if (result == DSDPIPE_END_OF_TRACK) {
        return pipe->dsd2pcm ? read_outside(reader, DSDPIPE_FRAME_AFTER) : DSDPIPE_OK;
    }
    return result;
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
    atomic_store(&pipe->reader_stopped, false);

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

    atomic_store(&reader->pipe->reader_stopped, true);
    dsdpipe_frame_queue_cancel(reader->output_queue);
    thrd_join(reader->thread, NULL);
    sa_free(reader);
}
