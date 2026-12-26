/**
 * @file decoder_batch.c
 * @brief Batch parallel DST decoder implementation using sa_tpool
 *
 * This implementation uses the sa_tpool thread pool to decode multiple
 * DST frames in parallel. Each worker thread has its own dst_decoder_t
 * instance to avoid sharing state.
 *
 * SPDX-License-Identifier: MIT
 */


#include <libdst/decoder_batch.h>
#include <libdst/decoder.h>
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

/** Frames in flight; larger batches are decoded in slices of this size */
#define DST_QUEUE_SIZE 128

/*============================================================================
 * Types
 *============================================================================*/

/** One frame handed to a worker thread */
typedef struct dst_decode_job_s {
    dst_batch_decoder_t *batch_decoder;
    const uint8_t *input;
    size_t input_size;
    uint8_t *output;
    size_t output_size;
    int error;
} dst_decode_job_t;

struct dst_batch_decoder_s {
    int thread_count;           /**< Number of decoder instances */
    sa_tpool *pool;
    int owns_pool;              /**< True if we created the pool */
    sa_tpool_process *queue;
    dst_decode_job_t jobs[DST_QUEUE_SIZE];

    /* Decoder instances, borrowed by workers for one frame at a time */
    dst_decoder_t **decoders;
    int *decoder_available;     /**< 1 = available */
    int available_count;
    mtx_t pool_mutex;           /**< Protects decoder_available and available_count */
    cnd_t pool_cond;            /**< Signals that a decoder became available */
};

/*============================================================================
 * Decoder Pool Management
 *============================================================================*/

/**
 * @brief Acquire a decoder from the pool (blocks if none available)
 *
 * Returns the decoder and sets *index to the decoder's index for release.
 */
static dst_decoder_t *acquire_decoder(dst_batch_decoder_t *dec, int *index)
{
    int i;
    dst_decoder_t *decoder = NULL;

    mtx_lock(&dec->pool_mutex);

    /* Wait until a decoder is available */
    while (dec->available_count == 0) {
        cnd_wait(&dec->pool_cond, &dec->pool_mutex);
    }

    /* Find and acquire an available decoder */
    for (i = 0; i < dec->thread_count; i++) {
        if (dec->decoder_available[i]) {
            dec->decoder_available[i] = 0;
            dec->available_count--;
            decoder = dec->decoders[i];
            *index = i;
            break;
        }
    }

    mtx_unlock(&dec->pool_mutex);

    return decoder;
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
    int out_len = 0;
    int index;
    dst_decoder_t *decoder = acquire_decoder(job->batch_decoder, &index);

    job->error = dst_decoder_decode(decoder, job->input, (int)job->input_size,
                                    job->output, &out_len);
    job->output_size = (size_t)out_len;

    release_decoder(job->batch_decoder, index);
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
    dec->decoder_available = (int *)sa_calloc((size_t)threads, sizeof(int));
    dec->decoders = (dst_decoder_t **)sa_calloc((size_t)threads, sizeof(dst_decoder_t *));
    if (!dec->decoder_available || !dec->decoders) {
        goto fail;
    }

    for (i = 0; i < threads; i++) {
        if (dst_decoder_init(&dec->decoders[i], channel_count, DST_SAMPLE_RATE) != 0) {
            goto fail;
        }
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
            dst_decoder_close(decoder->decoders[i]);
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

/** Decode up to DST_QUEUE_SIZE frames */
static int decode_slice(dst_batch_decoder_t *decoder,
                        const uint8_t *inputs[], const size_t input_sizes[],
                        uint8_t *outputs[], size_t output_sizes[],
                        size_t count)
{
    size_t dispatched, i;
    int first_error = 0;

    for (dispatched = 0; dispatched < count; dispatched++) {
        dst_decode_job_t *job = &decoder->jobs[dispatched];

        job->batch_decoder = decoder;
        job->input = inputs[dispatched];
        job->input_size = input_sizes[dispatched];
        job->output = outputs[dispatched];
        job->output_size = 0;
        job->error = 0;

        if (sa_tpool_dispatch(decoder->pool, decoder->queue, dst_decode_worker, job) != 0) {
            break;
        }
    }

    /* Workers own the jobs and buffers until every dispatched result is back */
    for (i = 0; i < dispatched; i++) {
        sa_tpool_result *result = sa_tpool_next_result_wait(decoder->queue);
        if (!result) {
            return -1;
        }
        sa_tpool_delete_result(result, 0);
    }

    for (i = 0; i < count; i++) {
        const dst_decode_job_t *job = &decoder->jobs[i];
        const int error = i < dispatched ? job->error : -1;

        output_sizes[i] = error ? 0 : job->output_size;
        if (error && !first_error) {
            first_error = error;
        }
    }

    return first_error;
}

int dst_batch_decode(dst_batch_decoder_t *decoder,
                     const uint8_t *inputs[], const size_t input_sizes[],
                     uint8_t *outputs[], size_t output_sizes[],
                     size_t count)
{
    int first_error = 0;
    size_t start;

    if (!decoder || !inputs || !input_sizes || !outputs || !output_sizes) {
        return -1;
    }

    for (start = 0; start < count; start += DST_QUEUE_SIZE) {
        const size_t n = count - start < DST_QUEUE_SIZE ? count - start : DST_QUEUE_SIZE;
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
