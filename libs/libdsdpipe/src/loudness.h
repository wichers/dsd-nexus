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

#ifndef LIBDSDPIPE_LOUDNESS_H
#define LIBDSDPIPE_LOUDNESS_H

#include "dsdpipe_internal.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Measures one track after the other, and keeps what it needs for the album */
typedef struct dsdpipe_loudness_s dsdpipe_loudness_t;

/**
 * @param format Format of the PCM frames
 * @return NULL without memory
 */
dsdpipe_loudness_t *dsdpipe_loudness_create(const dsdpipe_format_t *format);

/** @param meter May be NULL */
void dsdpipe_loudness_destroy(dsdpipe_loudness_t *meter);

void dsdpipe_loudness_start_track(dsdpipe_loudness_t *meter);

/**
 * @param pcm Whole samples of all channels
 * @return DSDPIPE_OK or DSDPIPE_ERROR_OUT_OF_MEMORY
 */
int dsdpipe_loudness_add(dsdpipe_loudness_t *meter, const dsdpipe_buffer_t *pcm);

/**
 * @brief Loudness of the audio since dsdpipe_loudness_start_track(), in LUFS
 * @return -INFINITY if it is silent or shorter than 0.4 s
 */
double dsdpipe_loudness_of_track(const dsdpipe_loudness_t *meter);

/**
 * @brief Loudness of all tracks together, like dsdpipe_loudness_of_track()
 */
double dsdpipe_loudness_of_album(const dsdpipe_loudness_t *meter);

#ifdef __cplusplus
}
#endif

#endif /* LIBDSDPIPE_LOUDNESS_H */
