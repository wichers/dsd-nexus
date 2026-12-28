/**
 * @file decoder_batch.c
 * @brief Batch parallel DST decoder implementation using sa_tpool
 *
 * A batch is split into groups of consecutive frames, the unit that the SIMD
 * decoder handles at once, and each group is one thread pool job. Workers
 * borrow a group decoder for the duration of a job.
 *
 * SPDX-License-Identifier: MIT
 */


#include <libdst/decoder_batch.h>
#include "dst_group.h"
#include <libsautil/sa_tpool.h>
#include <libsautil/cpu.h>
#include <libsautil/mem.h>

#include <stdlib.h>
#include <string.h>
#include <libsautil/sa_threads.h>

/*============================================================================
 * Constants
 *============================================================================*/

/** Default sample rate for DSD64 */
#define DST_SAMPLE_RATE 2822400

/** Maximum threads to use (sanity limit) */
#define DST_MAX_THREADS 64

/** Groups in flight; larger batches are decoded in slices of this many groups */
#define DST_QUEUE_SIZE 128

/*============================================================================
 * Types
 *============================================================================*/

/** Group of consecutive frames handed to a worker thread */
typedef struct dst_decode_job_s {
    dst_batch_decoder_t *batch_decoder;
    const uint8_t **inputs;
    const size_t *input_sizes;
    uint8_t **outputs;
    size_t *output_sizes;
    size_t count;
    int error;
} dst_decode_job_t;

struct dst_batch_decoder_s {
    int channel_count;
    int thread_count;           /**< Number of group decoder slots */
    int group_size;             /**< Frames per job */
    sa_tpool *pool;
    int owns_pool;              /**< True if we created the pool */
    sa_tpool_process *queue;
    dst_decode_job_t jobs[DST_QUEUE_SIZE];

    /* Group decoders, borrowed by workers for one job at a time. They are large,
     * so a slot stays empty until that many workers are busy at once. */
    dst_group_t **decoders;
    int *decoder_available;     /**< 1 = available */
    int available_count;
    mtx_t pool_mutex;           /**< Protects decoder_available and available_count */
    cnd_t pool_cond;            /**< Signals that a decoder became available */
};

/*============================================================================
 * Decoder Pool Management
 *============================================================================*/

/**
 * @brief Acquire a decoder slot (blocks if none available)
 *
 * A slot whose decoder cannot be allocated is not used again. The first one always
 * has a decoder, so there is always one to wait for.
 *
 * @return Slot index
 */
static int acquire_decoder(dst_batch_decoder_t *dec)
{
    int index;

    do {
        index = 0;
        mtx_lock(&dec->pool_mutex);
        while (dec->available_count == 0) {
            cnd_wait(&dec->pool_cond, &dec->pool_mutex);
        }
        while (!dec->decoder_available[index]) {
            index++;
        }
        dec->decoder_available[index] = 0;
        dec->available_count--;
        mtx_unlock(&dec->pool_mutex);

        if (!dec->decoders[index]) {
            dec->decoders[index] = dst_group_create(dec->channel_count, DST_SAMPLE_RATE);
        }
    } while (!dec->decoders[index]);

    return index;
}

/**
 * @brief Release a decoder back to the pool
 */
static void release_decoder(dst_batch_decoder_t *dec, int index)
{
    mtx_lock(&dec->pool_mutex);
    dec->decoder_available[index] = 1;
    dec->available_count++;
    cnd_signal(&dec->pool_cond);
    mtx_unlock(&dec->pool_mutex);
}

/*============================================================================
 * Worker Function
 *============================================================================*/

static void *dst_decode_worker(void *arg)
{
    dst_decode_job_t *job = (dst_decode_job_t *)arg;
    dst_batch_decoder_t *dec = job->batch_decoder;
    int index = acquire_decoder(dec);

    job->error = dst_group_decode(dec->decoders[index], job->inputs, job->input_sizes,
                                  job->outputs, job->output_sizes, job->count);

    release_decoder(dec, index);
    return job;
}

/*============================================================================
 * Public API
 *============================================================================*/

dst_batch_decoder_t *dst_batch_decoder_create(int channel_count, int thread_count)
{
    dst_batch_decoder_t *dec;
    sa_tpool *pool;
    int actual_threads;

    /* Determine thread count */
    if (thread_count <= 0) {
        actual_threads = sa_cpu_count();
        if (actual_threads <= 0) {
            actual_threads = 4;  /* Fallback */
        }
    } else {
        actual_threads = thread_count;
    }

    if (actual_threads > DST_MAX_THREADS) {
        actual_threads = DST_MAX_THREADS;
    }

    /* Create thread pool */
    pool = sa_tpool_init(actual_threads);
    if (!pool) {
        return NULL;
    }

    /* Create decoder with this pool */
    dec = dst_batch_decoder_create_with_pool(channel_count, pool);
    if (!dec) {
        sa_tpool_destroy(pool);
        return NULL;
    }

    dec->owns_pool = 1;
    return dec;
}

dst_batch_decoder_t *dst_batch_decoder_create_with_pool(int channel_count,
                                                         sa_tpool *pool)
{
    dst_batch_decoder_t *dec;
    int threads;
    int i;

    if (!pool) {
        return NULL;
    }

    threads = sa_tpool_size(pool);
    if (threads <= 0) {
        return NULL;
    }

    dec = (dst_batch_decoder_t *)sa_calloc(1, sizeof(*dec));
    if (!dec) {
        return NULL;
    }

    if (mtx_init(&dec->pool_mutex, mtx_plain) != thrd_success) {
        sa_free(dec);
        return NULL;
    }
    if (cnd_init(&dec->pool_cond) != thrd_success) {
        mtx_destroy(&dec->pool_mutex);
        sa_free(dec);
        return NULL;
    }

    dec->pool = pool;
    dec->thread_count = threads;
    dec->channel_count = channel_count;
    dec->group_size = dst_group_size();
    dec->decoder_available = (int *)sa_calloc((size_t)threads, sizeof(int));
    dec->decoders = (dst_group_t **)sa_calloc((size_t)threads, sizeof(dst_group_t *));
    if (!dec->decoder_available || !dec->decoders) {
        goto fail;
    }

    /* Also validates the channel count */
    dec->decoders[0] = dst_group_create(channel_count, DST_SAMPLE_RATE);
    if (!dec->decoders[0]) {
        goto fail;
    }
    for (i = 0; i < threads; i++) {
        dec->decoder_available[i] = 1;
    }
    dec->available_count = threads;

    dec->queue = sa_tpool_process_init(pool, DST_QUEUE_SIZE, 0);
    if (!dec->queue) {
        goto fail;
    }

    return dec;

fail:
    dst_batch_decoder_destroy(dec);
    return NULL;
}

void dst_batch_decoder_destroy(dst_batch_decoder_t *decoder)
{
    int i;

    if (!decoder) {
        return;
    }

    if (decoder->queue) {
        sa_tpool_process_destroy(decoder->queue);
    }

    if (decoder->decoders) {
        for (i = 0; i < decoder->thread_count; i++) {
            dst_group_destroy(decoder->decoders[i]);
        }
        sa_free(decoder->decoders);
    }
    sa_free(decoder->decoder_available);

    cnd_destroy(&decoder->pool_cond);
    mtx_destroy(&decoder->pool_mutex);

    if (decoder->owns_pool) {
        sa_tpool_destroy(decoder->pool);
    }

    sa_free(decoder);
}

/** Decode up to DST_QUEUE_SIZE groups */
static int decode_slice(dst_batch_decoder_t *decoder,
                        const uint8_t *inputs[], const size_t input_sizes[],
                        uint8_t *outputs[], size_t output_sizes[],
                        size_t count)
{
    const size_t group_size = (size_t)decoder->group_size;
    size_t jobs = 0, dispatched = 0, start, i;
    int first_error = 0;

    for (start = 0; start < count; start += group_size) {
        dst_decode_job_t *job = &decoder->jobs[jobs++];

        job->batch_decoder = decoder;
        job->inputs = inputs + start;
        job->input_sizes = input_sizes + start;
        job->outputs = outputs + start;
        job->output_sizes = output_sizes + start;
        job->count = count - start < group_size ? count - start : group_size;

        if (sa_tpool_dispatch(decoder->pool, decoder->queue, dst_decode_worker, job) == 0) {
            dispatched++;
        } else {
            /* Out of memory for the queue: decode on this thread */
            dst_decode_worker(job);
        }
    }

    /* Workers own the jobs and buffers until every dispatched result is back */
    for (i = 0; i < dispatched; i++) {
        sa_tpool_result *result = sa_tpool_next_result_wait(decoder->queue);
        if (!result) {
            return DST_ERROR_THREAD_POOL;
        }
        sa_tpool_delete_result(result, 0);
    }

    for (i = 0; i < jobs && !first_error; i++) {
        first_error = decoder->jobs[i].error;
    }
    return first_error;
}

int dst_batch_decode(dst_batch_decoder_t *decoder,
                     const uint8_t *inputs[], const size_t input_sizes[],
                     uint8_t *outputs[], size_t output_sizes[],
                     size_t count)
{
    int first_error = 0;
    size_t slice, start;

    if (!decoder || !inputs || !input_sizes || !outputs || !output_sizes) {
        return DST_ERROR_INVALID_ARG;
    }

    memset(output_sizes, 0, count * sizeof(*output_sizes));
    slice = (size_t)DST_QUEUE_SIZE * decoder->group_size;

    for (start = 0; start < count; start += slice) {
        const size_t n = count - start < slice ? count - start : slice;
        const int error = decode_slice(decoder, inputs + start, input_sizes + start,
                                       outputs + start, output_sizes + start, n);
        if (error && !first_error) {
            first_error = error;
        }
    }

    return first_error;
}

int dst_batch_decoder_thread_count(const dst_batch_decoder_t *decoder)
{
    if (!decoder) {
        return 0;
    }
    return decoder->thread_count;
}
