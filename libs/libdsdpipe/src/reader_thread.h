/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Async reader thread for pre-fetching audio frames
 * The reader thread reads frames from the source in the background,
 * allowing the main thread to decode without waiting for I/O.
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

#ifndef LIBDSDPIPE_READER_THREAD_H
#define LIBDSDPIPE_READER_THREAD_H

#include "dsdpipe_internal.h"
#include "frame_queue.h"
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Opaque reader thread type
 */
typedef struct dsdpipe_reader_thread_s dsdpipe_reader_thread_t;

/**
 * @brief Start a thread that reads one track into a queue
 *
 * The thread reads until the end of the track, an error, dsdpipe_cancel() or
 * dsdpipe_reader_thread_destroy(), and then signals EOF on the queue.
 *
 * @param pipe Pipeline to read from
 * @param output_queue Queue to push frames to
 * @param track_number Track number to read (1-based)
 * @return New reader thread, or NULL on error
 */
dsdpipe_reader_thread_t *dsdpipe_reader_thread_create(
    dsdpipe_t *pipe,
    dsdpipe_frame_queue_t *output_queue,
    uint8_t track_number);

/**
 * @brief Get the result of reading the track
 *
 * Valid only after the queue has returned its last frame.
 *
 * @param reader Reader thread
 * @return Error code (DSDPIPE_OK if no error)
 */
int dsdpipe_reader_thread_get_error(const dsdpipe_reader_thread_t *reader);

/**
 * @brief Make a full frame of silence; a DST frame is stored uncompressed
 */
void dsdpipe_fill_silent_frame(dsdpipe_buffer_t *buffer);

/**
 * @brief Read the frame in front of the track or behind it, silence if there is none
 *
 * @param pipe Pipeline during a run
 * @param role DSDPIPE_FRAME_BEFORE or DSDPIPE_FRAME_AFTER, see read_outside of the source
 * @param frame Receives a buffer that the caller releases
 */
int dsdpipe_read_outside_frame(dsdpipe_t *pipe, dsdpipe_frame_role_t role,
                               dsdpipe_buffer_t **frame);

/**
 * @brief Stop and destroy the reader thread
 *
 * Cancels any pending read and waits for the thread to exit.
 *
 * @param reader Reader thread to destroy (may be NULL)
 */
void dsdpipe_reader_thread_destroy(dsdpipe_reader_thread_t *reader);

#ifdef __cplusplus
}
#endif

#endif /* LIBDSDPIPE_READER_THREAD_H */
