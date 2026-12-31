/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Loudness of converted tracks, as in ITU-R BS.1770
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

#include "loudness.h"

#include "pcm_samples.h"

#include <libsautil/mem.h>

#include <math.h>
#include <string.h>

/** The power is measured in blocks of four steps, and a block starts at every step */
#define STEPS_PER_SECOND 10
#define STEPS_PER_BLOCK  4

#define MAX_STAGES 4

/** Highest sample rate that is measured as it is, see design_filters() */
#define STANDARD_RATE 48000

/** Blocks below this loudness do not count, nor do those that are 10 LU below the rest */
#define ABSOLUTE_GATE (-70.0)
#define RELATIVE_GATE 0.1

#define PI 3.14159265358979323846

/** Second order filter, with a0 = 1 */
typedef struct stage_s {
    double b0, b1, b2, a1, a2;
    double state1[DSDPIPE_MAX_CHANNELS];
    double state2[DSDPIPE_MAX_CHANNELS];
} stage_t;

struct dsdpipe_loudness_s {
    size_t channels;
    double weights[DSDPIPE_MAX_CHANNELS];
    stage_t stages[MAX_STAGES];
    size_t stage_count;

    size_t samples_per_step;        /**< Of one channel */
    size_t samples_in_step;
    double sums[DSDPIPE_MAX_CHANNELS]; /**< Squares of the current step */
    double steps[STEPS_PER_BLOCK];  /**< Power of the last steps, as a ring */
    size_t step_count;              /**< Of the current track */

    double *blocks;                 /**< Power of the blocks of all tracks */
    size_t block_count;
    size_t block_capacity;
    size_t track_start;             /**< First block of the current track */
};

static void set_stage(stage_t *stage, double b0, double b1, double b2,
                      double a0, double a1, double a2)
{
    stage->b0 = b0 / a0;
    stage->b1 = b1 / a0;
    stage->b2 = b2 / a0;
    stage->a1 = a1 / a0;
    stage->a2 = a2 / a0;
}

static void set_low_pass(stage_t *stage, double sample_rate, double frequency, double q)
{
    const double k = tan(PI * frequency / sample_rate);

    set_stage(stage, k * k, 2.0 * k * k, k * k,
              1.0 + k / q + k * k, 2.0 * (k * k - 1.0), 1.0 - k / q + k * k);
}

/**
 * @brief Make the filters of the standard for a sample rate
 *
 * The standard only has coefficients for 48 kHz. These are the analog filters
 * behind them: a shelf for the effect of the head, and a high-pass.
 */
static void design_filters(dsdpipe_loudness_t *meter, double sample_rate)
{
    double k = tan(PI * 1681.974450955533 / sample_rate);
    double q = 0.7071752369554196;
    const double high = pow(10.0, 3.999843853973347 / 20.0);
    const double band = pow(high, 0.4996667741545416);

    set_stage(&meter->stages[0], high + band * k / q + k * k, 2.0 * (k * k - high),
              high - band * k / q + k * k,
              1.0 + k / q + k * k, 2.0 * (k * k - 1.0), 1.0 - k / q + k * k);

    k = tan(PI * 38.13547087602444 / sample_rate);
    q = 0.5003270373238773;
    /* As in the standard, the gain of the high-pass is not exactly 1 */
    const double a0 = 1.0 + k / q + k * k;
    set_stage(&meter->stages[1], a0, -2.0 * a0, a0,
              a0, 2.0 * (k * k - 1.0), 1.0 - k / q + k * k);
    meter->stage_count = 2;

    /* Without this the inaudible noise of DSD would count at the higher rates */
    if (sample_rate > STANDARD_RATE) {
        set_low_pass(&meter->stages[2], sample_rate, STANDARD_RATE / 2.0, 0.541196100146197);
        set_low_pass(&meter->stages[3], sample_rate, STANDARD_RATE / 2.0, 1.306562964876377);
        meter->stage_count = 4;
    }
}

static double channel_weight(uint16_t channels, uint16_t channel)
{
    const uint32_t speaker = dsdpipe_channel_speaker(channels, channel);

    if (speaker == DSDPIPE_SPEAKER_LFE) {
        return 0.0;
    }
    return (speaker & DSDPIPE_SPEAKERS_REAR) ? 1.41 : 1.0;
}

dsdpipe_loudness_t *dsdpipe_loudness_create(const dsdpipe_format_t *format)
{
    dsdpipe_loudness_t *meter = (dsdpipe_loudness_t *)sa_calloc(1, sizeof(*meter));
    if (!meter) {
        return NULL;
    }

    meter->channels = format->channel_count;
    for (uint16_t i = 0; i < format->channel_count; i++) {
        meter->weights[i] = channel_weight(format->channel_count, i);
    }
    meter->samples_per_step = format->sample_rate / STEPS_PER_SECOND;
    design_filters(meter, format->sample_rate);
    return meter;
}

void dsdpipe_loudness_destroy(dsdpipe_loudness_t *meter)
{
    if (meter) {
        sa_free(meter->blocks);
        sa_free(meter);
    }
}

void dsdpipe_loudness_start_track(dsdpipe_loudness_t *meter)
{
    for (size_t i = 0; i < meter->stage_count; i++) {
        memset(meter->stages[i].state1, 0, sizeof(meter->stages[i].state1));
        memset(meter->stages[i].state2, 0, sizeof(meter->stages[i].state2));
    }
    memset(meter->sums, 0, sizeof(meter->sums));
    meter->samples_in_step = 0;
    meter->step_count = 0;
    meter->track_start = meter->block_count;
}

/**
 * @brief Filter samples and add their squares to the current step
 *
 * @param channels Only fast if it is a constant
 */
static inline void add_squares(dsdpipe_loudness_t *meter, const float *floats,
                               const double *doubles, size_t samples, const size_t channels)
{
    for (size_t i = 0; i < samples; i++) {
        double values[DSDPIPE_MAX_CHANNELS];

        for (size_t c = 0; c < channels; c++) {
            values[c] = doubles ? doubles[i * channels + c] : (double)floats[i * channels + c];
        }
        for (size_t s = 0; s < meter->stage_count; s++) {
            stage_t *stage = &meter->stages[s];
            for (size_t c = 0; c < channels; c++) {
                const double in = values[c];
                const double out = stage->b0 * in + stage->state1[c];
                stage->state1[c] = stage->b1 * in - stage->a1 * out + stage->state2[c];
                stage->state2[c] = stage->b2 * in - stage->a2 * out;
                values[c] = out;
            }
        }
        for (size_t c = 0; c < channels; c++) {
            meter->sums[c] += values[c] * values[c];
        }
    }
}

/**
 * @brief End a step, and with it the block that it completes
 */
static int finish_step(dsdpipe_loudness_t *meter)
{
    double power = 0.0;

    for (size_t c = 0; c < meter->channels; c++) {
        power += meter->weights[c] * meter->sums[c] / (double)meter->samples_per_step;
    }
    memset(meter->sums, 0, sizeof(meter->sums));
    meter->samples_in_step = 0;
    meter->steps[meter->step_count++ % STEPS_PER_BLOCK] = power;
    if (meter->step_count < STEPS_PER_BLOCK) {
        return DSDPIPE_OK;
    }

    if (meter->block_count == meter->block_capacity) {
        const size_t capacity = meter->block_capacity > 0 ? 2 * meter->block_capacity : 4096;
        double *blocks = (double *)sa_realloc(meter->blocks, capacity * sizeof(*blocks));
        if (!blocks) {
            return DSDPIPE_ERROR_OUT_OF_MEMORY;
        }
        meter->blocks = blocks;
        meter->block_capacity = capacity;
    }
    power = 0.0;
    for (size_t i = 0; i < STEPS_PER_BLOCK; i++) {
        power += meter->steps[i] / STEPS_PER_BLOCK;
    }
    meter->blocks[meter->block_count++] = power;
    return DSDPIPE_OK;
}

int dsdpipe_loudness_add(dsdpipe_loudness_t *meter, const dsdpipe_buffer_t *pcm)
{
    const bool is_double = (pcm->format.type == DSDPIPE_FORMAT_PCM_FLOAT64);
    const size_t samples = dsdpipe_pcm_sample_count(pcm) / meter->channels;
    size_t done = 0;

    while (done < samples) {
        const size_t left_in_step = meter->samples_per_step - meter->samples_in_step;
        const size_t left = samples - done;
        const size_t count = left < left_in_step ? left : left_in_step;
        const size_t offset = done * meter->channels;
        const float *floats = is_double ? NULL : (const float *)pcm->data + offset;
        const double *doubles = is_double ? (const double *)pcm->data + offset : NULL;

        switch (meter->channels) {
        case 2:  add_squares(meter, floats, doubles, count, 2); break;
        case 5:  add_squares(meter, floats, doubles, count, 5); break;
        case 6:  add_squares(meter, floats, doubles, count, 6); break;
        default: add_squares(meter, floats, doubles, count, meter->channels); break;
        }
        done += count;
        meter->samples_in_step += count;
        if (meter->samples_in_step == meter->samples_per_step) {
            const int result = finish_step(meter);
            if (result != DSDPIPE_OK) {
                return result;
            }
        }
    }
    return DSDPIPE_OK;
}

/**
 * @brief Average power of the blocks above a limit, 0 if there are none
 */
static double average_above(const double *blocks, size_t count, double limit)
{
    double sum = 0.0;
    size_t used = 0;

    for (size_t i = 0; i < count; i++) {
        if (blocks[i] > limit) {
            sum += blocks[i];
            used++;
        }
    }
    return used > 0 ? sum / (double)used : 0.0;
}

static double loudness_of(const double *blocks, size_t count)
{
    const double absolute_limit = pow(10.0, (ABSOLUTE_GATE + 0.691) / 10.0);
    const double relative_limit = RELATIVE_GATE * average_above(blocks, count, absolute_limit);
    const double power = average_above(blocks, count, relative_limit > absolute_limit
                                                          ? relative_limit : absolute_limit);

    return power > 0.0 ? 10.0 * log10(power) - 0.691 : -INFINITY;
}

double dsdpipe_loudness_of_track(const dsdpipe_loudness_t *meter)
{
    return loudness_of(meter->blocks + meter->track_start, meter->block_count - meter->track_start);
}

double dsdpipe_loudness_of_album(const dsdpipe_loudness_t *meter)
{
    return loudness_of(meter->blocks, meter->block_count);
}
