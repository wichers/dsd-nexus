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

/** Samples that are handled at once; compilers make vector code of loops this long */
#define PCM_BLOCK 8

/** @brief Triangular noise between -1 and 1; the generator is SplitMix64 */
static double next_noise(dsdpipe_dither_t *dither)
{
    uint64_t bits = (dither->state += 0x9E3779B97F4A7C15u);
    bits = (bits ^ (bits >> 30)) * 0xBF58476D1CE4E5B9u;
    bits = (bits ^ (bits >> 27)) * 0x94D049BB133111EBu;
    bits ^= bits >> 31;

    return ((double)(bits >> 32) - (double)(bits & 0xFFFFFFFFu)) * (1.0 / 4294967296.0);
}

/** @brief Has no branches: the sign of audio cannot be predicted, which costs more than the rest */
static int32_t round_and_limit(double value, double maximum)
{
    value = value > maximum ? maximum : value;
    value = value < -maximum - 1.0 ? -maximum - 1.0 : value;
    return (int32_t)(value + copysign(0.5, value));
}

size_t dsdpipe_pcm_sample_count(const dsdpipe_buffer_t *pcm)
{
    return pcm->size / (pcm->format.bits_per_sample / 8);
}

/** @brief Amplify samples; returns the largest absolute value */
static float amplify_floats(float *samples, size_t count, float gain)
{
    float peaks[PCM_BLOCK] = {0};
    float peak = 0.0f;
    size_t i = 0;

    for (; i + PCM_BLOCK <= count; i += PCM_BLOCK) {
        for (size_t k = 0; k < PCM_BLOCK; k++) {
            samples[i + k] *= gain;
            const float size = fabsf(samples[i + k]);
            peaks[k] = size > peaks[k] ? size : peaks[k];
        }
    }
    for (; i < count; i++) {
        samples[i] *= gain;
        peak = fmaxf(peak, fabsf(samples[i]));
    }
    for (size_t k = 0; k < PCM_BLOCK; k++) {
        peak = fmaxf(peak, peaks[k]);
    }
    return peak;
}

/** @brief amplify_floats() for double precision */
static double amplify_doubles(double *samples, size_t count, double gain)
{
    double peaks[PCM_BLOCK] = {0};
    double peak = 0.0;
    size_t i = 0;

    for (; i + PCM_BLOCK <= count; i += PCM_BLOCK) {
        for (size_t k = 0; k < PCM_BLOCK; k++) {
            samples[i + k] *= gain;
            const double size = fabs(samples[i + k]);
            peaks[k] = size > peaks[k] ? size : peaks[k];
        }
    }
    for (; i < count; i++) {
        samples[i] *= gain;
        peak = fmax(peak, fabs(samples[i]));
    }
    for (size_t k = 0; k < PCM_BLOCK; k++) {
        peak = fmax(peak, peaks[k]);
    }
    return peak;
}

void dsdpipe_pcm_amplify(dsdpipe_buffer_t *pcm, double gain, dsdpipe_pcm_level_t *level)
{
    const size_t count = dsdpipe_pcm_sample_count(pcm);
    const bool is_double = (pcm->format.type == DSDPIPE_FORMAT_PCM_FLOAT64);
    const float *floats = (const float *)pcm->data;
    const double *doubles = (const double *)pcm->data;
    const double peak = is_double ? amplify_doubles((double *)pcm->data, count, gain)
                                  : amplify_floats((float *)pcm->data, count, (float)gain);

    level->peak = fmax(level->peak, peak);
    if (peak > 1.0) {
        for (size_t i = 0; i < count; i++) {
            level->loud_samples += (is_double ? fabs(doubles[i]) : fabsf(floats[i])) > 1.0;
        }
    }
}

uint32_t dsdpipe_speaker_mask(uint16_t channels)
{
    switch (channels) {
    case 3: return 0x07;
    case 5: return 0x37;
    case 6: return 0x3F;
    default: return 0;
    }
}

uint32_t dsdpipe_channel_speaker(uint16_t channels, uint16_t channel)
{
    uint32_t mask = dsdpipe_speaker_mask(channels);

    for (uint16_t i = 0; i < channel; i++) {
        mask &= mask - 1;
    }
    return mask & (~mask + 1);
}

void dsdpipe_pcm_amplify_lfe(dsdpipe_buffer_t *pcm, double gain)
{
    const uint16_t channels = pcm->format.channel_count;
    const size_t count = dsdpipe_pcm_sample_count(pcm);

    for (uint16_t channel = 0; channel < channels; channel++) {
        if (dsdpipe_channel_speaker(channels, channel) != DSDPIPE_SPEAKER_LFE) {
            continue;
        }
        for (size_t i = channel; i < count; i += channels) {
            if (pcm->format.type == DSDPIPE_FORMAT_PCM_FLOAT64) {
                ((double *)pcm->data)[i] *= gain;
            } else {
                ((float *)pcm->data)[i] *= (float)gain;
            }
        }
    }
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
