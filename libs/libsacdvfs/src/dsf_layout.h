/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Where the bytes of a DSF file come from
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

#include "sacd_id3.h"

#ifndef LIBSACDVFS_DSF_LAYOUT_H
#define LIBSACDVFS_DSF_LAYOUT_H

#include <stdint.h>

/** Size of the DSD chunk, the fmt chunk and the header of the data chunk */
#define DSF_HEADER_SIZE 92

typedef struct {
    uint32_t channels;
    uint32_t sample_rate;
    uint32_t frames;        /* SACD frames in the track */
    uint64_t audio_size;    /* Bytes, including the padding of the last blocks */
} dsf_layout_t;

/** Consecutive bytes of one channel */
typedef struct {
    uint32_t frame;         /* SACD frame in the track; past the last one for padding */
    uint32_t byte;          /* Offset in the channel's part of that frame */
    uint32_t channel;
    uint32_t count;
} dsf_run_t;

void dsf_layout_init(dsf_layout_t *layout, uint32_t channels, uint32_t sample_rate,
                     uint32_t frames);

/** Offset of the ID3 tag, which is also the end of the audio */
static inline uint64_t dsf_layout_tag_offset(const dsf_layout_t *layout)
{
    return DSF_HEADER_SIZE + layout->audio_size;
}

void dsf_layout_write_header(const dsf_layout_t *layout, uint64_t tag_size,
                             uint8_t header[DSF_HEADER_SIZE]);

/** Find the bytes at an offset in the audio, which must be below audio_size. */
void dsf_layout_find(const dsf_layout_t *layout, uint64_t audio_offset, dsf_run_t *run);

/** Copy the first count bytes of a run out of a frame with interleaved channels. */
void dsf_layout_copy(const dsf_layout_t *layout, const dsf_run_t *run, const uint8_t *frame,
                     uint32_t count, uint8_t *out);

#endif /* LIBSACDVFS_DSF_LAYOUT_H */
