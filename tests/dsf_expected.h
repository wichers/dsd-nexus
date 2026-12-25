/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Reference for the DSF files of a synthetic disc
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

#ifndef TESTS_DSF_EXPECTED_H
#define TESTS_DSF_EXPECTED_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "iso_builder.h"

/** Frame of a disc before compression, with interleaved channels. */
void dsf_expected_signal(int channels, uint32_t frame, uint8_t *dsd);

/** iso_frame_fn that compresses dsf_expected_signal(); opaque is the iso_area_t. */
size_t dsf_expected_dst_frame(void *opaque, uint32_t frame, uint8_t *data);

/** iso_frame_fn that stores dsf_expected_signal() as it is; opaque is the iso_area_t. */
size_t dsf_expected_dsd_frame(void *opaque, uint32_t frame, uint8_t *data);

typedef struct {
    uint8_t *data;
    size_t size;
    size_t tag_offset;
} dsf_expected_t;

/**
 * Build the DSF file of a track.
 *
 * @param first      Frame in the area where the track starts
 * @param is_silent  Tells which frames of the area are silent, or NULL
 */
void dsf_expected_build(dsf_expected_t *file, int channels, uint32_t first, uint32_t frames,
                        bool (*is_silent)(uint32_t frame), const uint8_t *tag, size_t tag_size);
void dsf_expected_free(dsf_expected_t *file);

#endif /* TESTS_DSF_EXPECTED_H */
