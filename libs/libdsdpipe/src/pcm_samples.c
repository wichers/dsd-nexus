/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Volume of converted PCM, and its conversion to integer samples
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

#include "pcm_samples.h"

#include <math.h>

/** @brief Triangular noise between -1 and 1; the generator is SplitMix64 */
static double next_noise(dsdpipe_dither_t *dither)
{
    uint64_t bits = (dither->state += 0x9E3779B97F4A7C15u);
    bits = (bits ^ (bits >> 30)) * 0xBF58476D1CE4E5B9u;
    bits = (bits ^ (bits >> 27)) * 0x94D049BB133111EBu;
    bits ^= bits >> 31;

    return ((double)(bits >> 32) - (double)(bits & 0xFFFFFFFFu)) * (1.0 / 4294967296.0);
}

static int32_t round_and_limit(double value, double maximum)
{
    if (value > maximum) {
        return (int32_t)maximum;
    }
    if (value < -maximum - 1.0) {
        return (int32_t)(-maximum - 1.0);
    }
    return (int32_t)(value < 0.0 ? value - 0.5 : value + 0.5);
}

size_t dsdpipe_pcm_sample_count(const dsdpipe_buffer_t *pcm)
{
    return pcm->size / (pcm->format.bits_per_sample / 8);
}

void dsdpipe_pcm_amplify(dsdpipe_buffer_t *pcm, double gain, dsdpipe_pcm_level_t *level)
{
    const size_t count = dsdpipe_pcm_sample_count(pcm);
    uint64_t loud = 0;

    if (pcm->format.type == DSDPIPE_FORMAT_PCM_FLOAT64) {
        double *samples = (double *)pcm->data;
        double peak = level->peak;
        for (size_t i = 0; i < count; i++) {
            samples[i] *= gain;
            const double size = fabs(samples[i]);
            peak = size > peak ? size : peak;
            loud += size > 1.0;
        }
        level->peak = peak;
    } else {
        float *samples = (float *)pcm->data;
        const float factor = (float)gain;
        float peak = (float)level->peak;
        for (size_t i = 0; i < count; i++) {
            samples[i] *= factor;
            const float size = fabsf(samples[i]);
            peak = size > peak ? size : peak;
            loud += size > 1.0f;
        }
        level->peak = peak;
    }
    level->loud_samples += loud;
}

void dsdpipe_pcm_to_integers(const dsdpipe_buffer_t *pcm, int32_t *out, int bit_depth,
                             dsdpipe_dither_t *dither)
{
    const size_t count = dsdpipe_pcm_sample_count(pcm);
    const bool is_double = (pcm->format.type == DSDPIPE_FORMAT_PCM_FLOAT64);
    const float *floats = (const float *)pcm->data;
    const double *doubles = (const double *)pcm->data;

    if (bit_depth == 16) {
        for (size_t i = 0; i < count; i++) {
            const double value = is_double ? doubles[i] : (double)floats[i];
            out[i] = round_and_limit(value * 32767.0 + next_noise(dither), 32767.0);
        }
    } else {
        for (size_t i = 0; i < count; i++) {
            const double value = is_double ? doubles[i] : (double)floats[i];
            out[i] = round_and_limit(value * 8388607.0, 8388607.0);
        }
    }
}
