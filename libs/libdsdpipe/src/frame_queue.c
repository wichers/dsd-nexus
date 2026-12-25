/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Thread-safe frame queue implementation
 * Uses a bounded circular buffer with mutex and condition variables
 * for synchronization between reader and decoder threads.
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


#include "frame_queue.h"
#include <libsautil/mem.h>

#include <stdlib.h>
#include <string.h>
#include <libsautil/sa_threads.h>

/*============================================================================
 * Frame Queue Structure
 *============================================================================*/

struct dsdpipe_frame_queue_s {
    /* Circular buffer of frame pointers */
    dsdpipe_buffer_t **frames;
    size_t capacity;
    size_t head;          /**< Next slot to write (producer) */
    size_t tail;          /**< Next slot to read (consumer) */
    size_t count;         /**< Current number of frames */
    size_t wanted;        /**< Frames the consumer waits for */

    /* Synchronization */
    mtx_t mutex;
    cnd_t not_full;    /**< Signaled when queue is not full */
    cnd_t filled;      /**< Signaled when queue holds the wanted frames */

    /* State flags */
    bool eof;             /**< End-of-file signaled */
    bool cancelled;       /**< Queue cancelled */
};

/*============================================================================
 * Public API
 *============================================================================*/

dsdpipe_frame_queue_t *dsdpipe_frame_queue_create(size_t capacity)
{
    dsdpipe_frame_queue_t *queue;

    if (capacity == 0) {
        return NULL;
    }

    queue = (dsdpipe_frame_queue_t *)sa_calloc(1, sizeof(*queue));
    if (!queue) {
        return NULL;
    }

    queue->frames = (dsdpipe_buffer_t **)sa_calloc(capacity, sizeof(dsdpipe_buffer_t *));
    if (!queue->frames) {
        sa_free(queue);
        return NULL;
    }

    queue->capacity = capacity;

    if (mtx_init(&queue->mutex, mtx_plain) != thrd_success) {
        sa_free(queue->frames);
        sa_free(queue);
        return NULL;
    }

    if (cnd_init(&queue->not_full) != thrd_success) {
        mtx_destroy(&queue->mutex);
        sa_free(queue->frames);
        sa_free(queue);
        return NULL;
    }

    if (cnd_init(&queue->filled) != thrd_success) {
        cnd_destroy(&queue->not_full);
        mtx_destroy(&queue->mutex);
        sa_free(queue->frames);
        sa_free(queue);
        return NULL;
    }

    return queue;
}

void dsdpipe_frame_queue_destroy(dsdpipe_frame_queue_t *queue)
{
    if (!queue) {
        return;
    }

    /* Drain any remaining frames */
    while (queue->count > 0) {
        dsdpipe_buffer_unref(queue->frames[queue->tail]);
        queue->tail = (queue->tail + 1) % queue->capacity;
        queue->count--;
    }

    cnd_destroy(&queue->filled);
    cnd_destroy(&queue->not_full);
    mtx_destroy(&queue->mutex);
    sa_free(queue->frames);
    sa_free(queue);
}

int dsdpipe_frame_queue_push(dsdpipe_frame_queue_t *queue,
                               dsdpipe_buffer_t *frame)
{
    if (!queue || !frame) {
        return -1;
    }

    mtx_lock(&queue->mutex);

    /* Wait while queue is full and not cancelled */
    while (queue->count >= queue->capacity && !queue->cancelled) {
        cnd_wait(&queue->not_full, &queue->mutex);
    }

    if (queue->cancelled) {
        mtx_unlock(&queue->mutex);
        return -1;
    }

    /* Add frame to queue */
    queue->frames[queue->head] = frame;
    queue->head = (queue->head + 1) % queue->capacity;
    queue->count++;

    if (queue->count >= queue->wanted) {
        cnd_signal(&queue->filled);
    }

    mtx_unlock(&queue->mutex);
    return 0;
}

size_t dsdpipe_frame_queue_pop_batch(dsdpipe_frame_queue_t *queue,
                                       dsdpipe_buffer_t **frames,
                                       size_t max_count)
{
    size_t popped = 0;

    mtx_lock(&queue->mutex);

    queue->wanted = (max_count < queue->capacity) ? max_count : queue->capacity;
    while (queue->count < queue->wanted && !queue->eof) {
        cnd_wait(&queue->filled, &queue->mutex);
    }

    while (popped < max_count && queue->count > 0) {
        frames[popped++] = queue->frames[queue->tail];
        queue->tail = (queue->tail + 1) % queue->capacity;
        queue->count--;
    }

    cnd_signal(&queue->not_full);
    mtx_unlock(&queue->mutex);

    return popped;
}

void dsdpipe_frame_queue_signal_eof(dsdpipe_frame_queue_t *queue)
{
    if (!queue) {
        return;
    }

    mtx_lock(&queue->mutex);
    queue->eof = true;
    cnd_broadcast(&queue->filled);
    mtx_unlock(&queue->mutex);
}

void dsdpipe_frame_queue_cancel(dsdpipe_frame_queue_t *queue)
{
    if (!queue) {
        return;
    }

    mtx_lock(&queue->mutex);
    queue->cancelled = true;
    cnd_broadcast(&queue->not_full);
    mtx_unlock(&queue->mutex);
}
