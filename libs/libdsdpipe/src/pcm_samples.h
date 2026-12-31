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

#ifndef LIBDSDPIPE_PCM_SAMPLES_H
#define LIBDSDPIPE_PCM_SAMPLES_H

#include "dsdpipe_internal.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Noise that keeps the error of rounding to 16 bits independent of the music
 *
 * Start each track with a zeroed one, so that its samples do not depend on the
 * tracks before it.
 */
typedef struct dsdpipe_dither_s {
    uint64_t state;
} dsdpipe_dither_t;

/**
 * @brief How loud a track is; 1.0 is full scale
 */
typedef struct dsdpipe_pcm_level_s {
    double peak;                    /**< Largest absolute value */
    uint64_t loud_samples;          /**< Above full scale, which integer formats cannot hold */
} dsdpipe_pcm_level_t;

/**
 * @brief Number of samples in a buffer from the PCM converter, all channels
 */
size_t dsdpipe_pcm_sample_count(const dsdpipe_buffer_t *pcm);

/**
 * @brief Change the volume and add the result to the level of the track
 */
void dsdpipe_pcm_amplify(dsdpipe_buffer_t *pcm, double gain, dsdpipe_pcm_level_t *level);

/** Bits of dsdpipe_speaker_mask(), as in the WAVE format */
#define DSDPIPE_SPEAKER_LFE   0x08u
#define DSDPIPE_SPEAKERS_REAR 0x30u

/**
 * @brief Speakers of the channels, in the order that DSD formats store them
 *
 * They are front left and right, center, low frequency, rear left and right.
 *
 * @return 0 if the number of channels does not tell
 */
uint32_t dsdpipe_speaker_mask(uint16_t channels);

/**
 * @brief Speaker of a channel, as a bit of dsdpipe_speaker_mask(); 0 if unknown
 */
uint32_t dsdpipe_channel_speaker(uint16_t channels, uint16_t channel);

/**
 * @brief Change the volume of the low frequency channel, if there is one
 */
void dsdpipe_pcm_amplify_lfe(dsdpipe_buffer_t *pcm, double gain);

/**
 * @brief Round samples to integers and limit them to the range of the format
 *
 * @param pcm Samples from the PCM converter
 * @param out Room for dsdpipe_pcm_sample_count() integers
 * @param bit_depth 16, with dither, or 24
 */
void dsdpipe_pcm_to_integers(const dsdpipe_buffer_t *pcm, int32_t *out, int bit_depth,
                             dsdpipe_dither_t *dither);

#ifdef __cplusplus
}
#endif

#endif /* LIBDSDPIPE_PCM_SAMPLES_H */
