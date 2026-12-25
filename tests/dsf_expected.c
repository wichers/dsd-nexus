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

#include "dsf_expected.h"

#include <stdlib.h>
#include <string.h>

#include "dst_encoder.h"

#define BLOCK 4096u

void dsf_expected_signal(int channels, uint32_t frame, uint8_t *dsd)
{
    dst_test_signal(dsd, channels, frame + 1);
}

size_t dsf_expected_dst_frame(void *opaque, uint32_t frame, uint8_t *data)
{
    const iso_area_t *area = opaque;
    dst_test_params_t params;
    uint8_t dsd[SACD_MAX_DSD_SIZE];

    dsf_expected_signal(area->channels, frame, dsd);
    /* A disc may hold frames that did not get smaller */
    if (frame % 10 == 7) {
        return dst_test_encode_raw(area->channels, dsd, data);
    }
    dst_test_default_params(&params, area->channels);
    return dst_test_encode(&params, dsd, data, SACD_MAX_DST_SIZE);
}

size_t dsf_expected_dsd_frame(void *opaque, uint32_t frame, uint8_t *data)
{
    const iso_area_t *area = opaque;

    dsf_expected_signal(area->channels, frame, data);
    return (size_t)area->channels * SACD_FRAME_SIZE_64;
}

static uint8_t *put(uint8_t *p, uint64_t value, int bytes)
{
    while (bytes--) {
        *p++ = (uint8_t)value;
        value >>= 8;
    }
    return p;
}

static uint8_t reverse_bits(uint8_t value)
{
    uint8_t result = 0;

    for (int i = 0; i < 8; i++) {
        result = (uint8_t)(result << 1 | (value >> i & 1));
    }
    return result;
}

void dsf_expected_build(dsf_expected_t *file, int channels, uint32_t first, uint32_t frames,
                        bool (*is_silent)(uint32_t frame), const uint8_t *tag, size_t tag_size)
{
    const size_t channel_bytes = (size_t)frames * SACD_FRAME_SIZE_64;
    const size_t blocks = (channel_bytes + BLOCK - 1) / BLOCK;
    const size_t audio = blocks * BLOCK * (size_t)channels;
    uint8_t dsd[SACD_MAX_DSD_SIZE];
    uint8_t *p;

    file->tag_offset = 92 + audio;
    file->size = file->tag_offset + tag_size;
    file->data = calloc(1, file->size);
    p = file->data;

    memcpy(p, "DSD ", 4);
    p = put(p + 4, 28, 8);
    p = put(p, file->size, 8);
    p = put(p, tag_size ? file->tag_offset : 0, 8);
    memcpy(p, "fmt ", 4);
    p = put(p + 4, 52, 8);
    p = put(p, 1, 4);
    p = put(p, 0, 4);
    p = put(p, channels == 6 ? 7 : channels == 5 ? 6 : (uint64_t)channels, 4);
    p = put(p, (uint64_t)channels, 4);
    p = put(p, 2822400, 4);
    p = put(p, 1, 4);
    p = put(p, channel_bytes * 8, 8);
    p = put(p, BLOCK, 4);
    p = put(p, 0, 4);
    memcpy(p, "data", 4);
    p = put(p + 4, 12 + audio, 8);

    for (size_t i = 0; i < channel_bytes; i++) {
        const uint32_t frame = first + (uint32_t)(i / SACD_FRAME_SIZE_64);
        const size_t byte = i % SACD_FRAME_SIZE_64;

        if (byte == 0) {
            if (is_silent && is_silent(frame)) {
                memset(dsd, 0x69, sizeof(dsd));
            } else {
                dsf_expected_signal(channels, frame, dsd);
            }
        }
        for (int c = 0; c < channels; c++) {
            p[(i / BLOCK * (size_t)channels + (size_t)c) * BLOCK + i % BLOCK] =
                reverse_bits(dsd[byte * (size_t)channels + (size_t)c]);
        }
    }
    if (tag_size) {
        memcpy(file->data + file->tag_offset, tag, tag_size);
    }
}

void dsf_expected_free(dsf_expected_t *file)
{
    free(file->data);
    memset(file, 0, sizeof(*file));
}
