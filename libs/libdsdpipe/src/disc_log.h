/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Results of the tracks of a run, and the disc log made from them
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


#ifndef LIBDSDPIPE_DISC_LOG_H
#define LIBDSDPIPE_DISC_LOG_H

#include "dsdpipe_internal.h"
#include "pcm_samples.h"

#include <libsautil/bprint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Damaged spots of a track that are named in the log; the rest is only counted */
#define DSDPIPE_MAX_LISTED_SPOTS 8

/**
 * @brief Damaged frames of one track, in the order of the audio
 */
typedef struct dsdpipe_damage_s {
    uint64_t frames;
    uint64_t spots;                 /**< Runs of neighbouring frames */
    uint64_t next_frame;            /**< Behind the last damaged frame */
    uint64_t first_frames[DSDPIPE_MAX_LISTED_SPOTS]; /**< Of the first spots */
} dsdpipe_damage_t;

/**
 * @brief What became of one selected track
 *
 * The reader thread writes unreadable, so it can only be used after that
 * thread has ended.
 */
typedef struct dsdpipe_track_log_s {
    uint8_t track_number;
    bool started;
    bool complete;                  /**< Read to its end and written without an error */
    uint64_t frames_done;
    uint64_t frames_total;
    dsdpipe_damage_t unreadable;
    dsdpipe_damage_t undecodable;
    dsdpipe_pcm_level_t level;      /**< Of the PCM outputs; the peak is 0 without them */
    double loudness;                /**< In LUFS, only measured for ReplayGain */
} dsdpipe_track_log_t;

/**
 * @brief Count a damaged frame; its number is higher than that of the one before
 */
void dsdpipe_damage_add(dsdpipe_damage_t *damage, uint64_t frame);

/**
 * @brief Peak of a track in dB, 0 at full scale
 */
double dsdpipe_peak_db(const dsdpipe_pcm_level_t *level);

/**
 * @brief Append a description such as "SACD, stereo, DSD64, DST"
 */
void dsdpipe_describe_source(AVBPrint *text, const dsdpipe_t *pipe);

/**
 * @brief Append a description such as "FLAC 24-bit"
 */
void dsdpipe_describe_sink(AVBPrint *text, const dsdpipe_t *pipe, const dsdpipe_sink_t *sink);

/**
 * @brief Append the settings of the PCM converter, such as "88200 Hz, volume +6.0 dB"
 */
void dsdpipe_describe_pcm(AVBPrint *text, const dsdpipe_t *pipe);

/**
 * @brief Write the log of the run that ends
 *
 * Needs the source, the sinks and the transforms of the run.
 *
 * @param album Album metadata, empty if it could not be read
 * @param result Result of the run
 * @return DSDPIPE_OK, or an error if the file cannot be written
 */
int dsdpipe_disc_log_write(const dsdpipe_t *pipe, const dsdpipe_metadata_t *album, int result);

#ifdef __cplusplus
}
#endif

#endif /* LIBDSDPIPE_DISC_LOG_H */
