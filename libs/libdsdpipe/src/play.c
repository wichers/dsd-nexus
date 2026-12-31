/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Reading a source as PCM or DSD from any position, for players
 * Playback is a run whose only sink keeps the samples in memory. The caller
 * takes the place of the reader thread and asks for one step at a time.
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

#include "disc_log.h"
#include "dsdpipe_internal.h"
#include "reader_thread.h"

#include <libsautil/mem.h>

#include <string.h>

/** A step, with the frame in front of the track and the one behind it */
#define PLAY_MAX_FRAMES (DSDPIPE_STEP_SIZE + 2)

struct dsdpipe_play_s {
    bool is_dsd;                    /**< Not converted, so that frames around the track are not needed */
    uint8_t *samples;               /**< Samples of the last step */
    size_t size;
    size_t capacity;
    dsdpipe_buffer_t *before;       /**< Frame in front of the position, until it is converted */
    uint64_t first_frame;           /**< Position of the last seek */
    bool has_position;
    bool at_end;
    dsdpipe_track_log_t log;        /**< Damage since the last seek */
};

/*============================================================================
 * Sink
 *============================================================================*/

static uint32_t memory_sink_get_capabilities(void *ctx)
{
    const dsdpipe_play_t *play = (const dsdpipe_play_t *)ctx;
    return play->is_dsd ? DSDPIPE_SINK_CAP_DSD : DSDPIPE_SINK_CAP_PCM;
}

static int memory_sink_write_frame(void *ctx, const dsdpipe_buffer_t *buffer)
{
    dsdpipe_play_t *play = (dsdpipe_play_t *)ctx;

    if (buffer->size > play->capacity - play->size) {
        return DSDPIPE_ERROR_INTERNAL;
    }
    memcpy(play->samples + play->size, buffer->data, buffer->size);
    play->size += buffer->size;
    return DSDPIPE_OK;
}

static const dsdpipe_sink_ops_t s_memory_sink_ops = {
    .get_capabilities = memory_sink_get_capabilities,
    .write_frame = memory_sink_write_frame
};

/*============================================================================
 * Playback
 *============================================================================*/

static void drop_before(dsdpipe_play_t *play)
{
    dsdpipe_buffer_unref(play->before);
    play->before = NULL;
}

/**
 * @brief Report a failure; the position is lost, so that reading needs a new one
 */
static int fail(dsdpipe_t *pipe, int result)
{
    pipe->play->has_position = false;
    dsdpipe_set_error(pipe, result, "Track %u: %s", pipe->progress.track_number,
                      dsdpipe_error_string(result));
    return result;
}

static int start(dsdpipe_t *pipe, dsdpipe_format_t *format, bool is_dsd)
{
    if (!pipe || !format) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }
    if (pipe->state == DSDPIPE_STATE_RUNNING) {
        dsdpipe_set_error(pipe, DSDPIPE_ERROR_ALREADY_RUNNING, NULL);
        return DSDPIPE_ERROR_ALREADY_RUNNING;
    }
    if (pipe->source.type == DSDPIPE_SOURCE_NONE) {
        dsdpipe_set_error(pipe, DSDPIPE_ERROR_NO_SOURCE, NULL);
        return DSDPIPE_ERROR_NO_SOURCE;
    }
    if (pipe->sink_count > 0) {
        dsdpipe_set_error(pipe, DSDPIPE_ERROR_INVALID_STATE, "Playback cannot have sinks");
        return DSDPIPE_ERROR_INVALID_STATE;
    }

    dsdpipe_play_t *play = (dsdpipe_play_t *)sa_calloc(1, sizeof(*play));
    dsdpipe_sink_t *sink = (dsdpipe_sink_t *)sa_calloc(1, sizeof(*sink));
    if (!play || !sink) {
        sa_free(play);
        sa_free(sink);
        dsdpipe_set_error(pipe, DSDPIPE_ERROR_OUT_OF_MEMORY, NULL);
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }

    play->is_dsd = is_dsd;
    sink->ops = &s_memory_sink_ops;
    sink->ctx = play;
    pipe->sinks[pipe->sink_count++] = sink;
    pipe->play = play;
    pipe->state = DSDPIPE_STATE_RUNNING;

    int result = dsdpipe_setup_run(pipe);
    if (result == DSDPIPE_OK) {
        if (is_dsd) {
            *format = pipe->source.format;
            format->type = DSDPIPE_FORMAT_DSD_RAW;
            play->capacity = PLAY_MAX_FRAMES * dsdpipe_dsd_frame_bytes(format);
        } else {
            *format = pipe->dsd2pcm->output_format;
            play->capacity = PLAY_MAX_FRAMES * dsdpipe_pcm_frame_bytes(format);
        }
        play->samples = (uint8_t *)sa_malloc(play->capacity);
        if (!play->samples) {
            result = DSDPIPE_ERROR_OUT_OF_MEMORY;
            dsdpipe_set_error(pipe, result, NULL);
        }
    }
    if (result != DSDPIPE_OK) {
        dsdpipe_play_stop(pipe);
        return result;
    }

    dsdpipe_init_progress(pipe);
    pipe->track_log = &play->log;
    return DSDPIPE_OK;
}

int dsdpipe_play_start(dsdpipe_t *pipe, dsdpipe_format_t *format)
{
    return start(pipe, format, false);
}

int dsdpipe_play_start_dsd(dsdpipe_t *pipe, dsdpipe_format_t *format)
{
    return start(pipe, format, true);
}

int dsdpipe_play_seek(dsdpipe_t *pipe, uint8_t track_number, uint64_t frame)
{
    if (!pipe) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }
    if (!pipe->play) {
        dsdpipe_set_error(pipe, DSDPIPE_ERROR_INVALID_STATE, NULL);
        return DSDPIPE_ERROR_INVALID_STATE;
    }

    dsdpipe_play_t *play = pipe->play;
    const dsdpipe_source_t *source = &pipe->source;
    uint64_t frames = 0;

    drop_before(play);
    pipe->progress.track_number = track_number;

    int result = source->ops->seek_track(source->ctx, track_number);
    if (result == DSDPIPE_OK) {
        result = source->ops->get_track_frames(source->ctx, track_number, &frames);
    }
    if (result == DSDPIPE_OK && frame > 0 && frame >= frames) {
        result = DSDPIPE_ERROR_INVALID_ARG;
    }

    if (play->is_dsd) {
        if (result == DSDPIPE_OK && frame > 0) {
            result = source->ops->seek_frame(source->ctx, frame);
        }
    } else if (result == DSDPIPE_OK && frame == 0) {
        result = dsdpipe_read_outside_frame(pipe, DSDPIPE_FRAME_BEFORE, &play->before);
    } else if (result == DSDPIPE_OK) {
        play->before = dsdpipe_buffer_alloc(pipe->dsd_pool);
        result = play->before ? source->ops->seek_frame(source->ctx, frame - 1)
                              : DSDPIPE_ERROR_OUT_OF_MEMORY;
        if (result == DSDPIPE_OK) {
            result = source->ops->read_frame(source->ctx, play->before);
        }
        if (result == DSDPIPE_OK) {
            play->before->format = source->format;
            play->before->role = DSDPIPE_FRAME_BEFORE;
            if (play->before->size == 0) {
                dsdpipe_fill_silent_frame(play->before);
            }
        }
    }
    if (result != DSDPIPE_OK) {
        return fail(pipe, result);
    }

    memset(&play->log, 0, sizeof(play->log));
    play->log.track_number = track_number;
    play->first_frame = frame;
    play->has_position = true;
    play->at_end = false;
    pipe->progress.frames_done = frame;
    pipe->progress.frames_total = frames;
    return DSDPIPE_OK;
}

/**
 * @brief Read the frames of a step, with those around the track
 *
 * The caller releases the frames, also on failure.
 */
static int read_step(dsdpipe_t *pipe, dsdpipe_buffer_t **frames, size_t *count)
{
    dsdpipe_play_t *play = pipe->play;
    const dsdpipe_source_t *source = &pipe->source;

    if (play->before) {
        frames[(*count)++] = play->before;
        play->before = NULL;
    }

    for (uint64_t i = 0; i < DSDPIPE_STEP_SIZE; i++) {
        dsdpipe_buffer_t *buffer = dsdpipe_buffer_alloc(pipe->dsd_pool);
        if (!buffer) {
            return DSDPIPE_ERROR_OUT_OF_MEMORY;
        }

        int result = source->ops->read_frame(source->ctx, buffer);
        if (result == DSDPIPE_END_OF_TRACK) {
            dsdpipe_buffer_unref(buffer);
            play->at_end = true;
            if (play->is_dsd) {
                return DSDPIPE_OK;
            }
            result = dsdpipe_read_outside_frame(pipe, DSDPIPE_FRAME_AFTER, &frames[*count]);
            *count += (result == DSDPIPE_OK);
            return result;
        }
        if (result != DSDPIPE_OK) {
            dsdpipe_buffer_unref(buffer);
            return result;
        }

        if (buffer->size == 0) {
            buffer->format = source->format;
            dsdpipe_fill_silent_frame(buffer);
            dsdpipe_damage_add(&play->log.unreadable, pipe->progress.frames_done + i);
        }
        frames[(*count)++] = buffer;
    }
    return DSDPIPE_OK;
}

int dsdpipe_play_read(dsdpipe_t *pipe, const void **samples, size_t *size)
{
    if (!pipe || !samples || !size) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    *samples = NULL;
    *size = 0;
    dsdpipe_play_t *play = pipe->play;
    if (!play || !play->has_position) {
        dsdpipe_set_error(pipe, DSDPIPE_ERROR_INVALID_STATE, NULL);
        return DSDPIPE_ERROR_INVALID_STATE;
    }
    if (play->at_end) {
        return DSDPIPE_OK;
    }

    dsdpipe_buffer_t *frames[PLAY_MAX_FRAMES] = {NULL};
    dsdpipe_buffer_t *decoded[PLAY_MAX_FRAMES];
    size_t count = 0;

    play->size = 0;
    int result = read_step(pipe, frames, &count);
    if (result == DSDPIPE_OK && count > 0) {
        result = dsdpipe_process_batch(pipe, frames, decoded, count);
    }
    dsdpipe_buffers_unref(frames, count);
    if (result == DSDPIPE_OK && atomic_load(&pipe->cancelled)) {
        result = DSDPIPE_ERROR_CANCELLED;
    }

    /* As in a conversion: not a damaged spot, but a source that is gone or is no DST */
    const uint64_t done = pipe->progress.frames_done - play->first_frame;
    if (result == DSDPIPE_OK && play->at_end && done > 0) {
        if (play->log.unreadable.frames == done) {
            result = DSDPIPE_ERROR_READ;
        } else if (play->log.undecodable.frames == done) {
            result = DSDPIPE_ERROR_DST_DECODE;
        }
    }
    if (result != DSDPIPE_OK) {
        return fail(pipe, result);
    }

    *samples = play->samples;
    *size = play->size;
    return DSDPIPE_OK;
}

void dsdpipe_play_stop(dsdpipe_t *pipe)
{
    if (!pipe || !pipe->play) {
        return;
    }

    drop_before(pipe->play);
    dsdpipe_release_run(pipe);
    sa_free(pipe->play->samples);
    sa_freep(&pipe->play);
    pipe->track_log = NULL;
    pipe->state = DSDPIPE_STATE_CONFIGURED;
    dsdpipe_clear_sinks(pipe);
}
