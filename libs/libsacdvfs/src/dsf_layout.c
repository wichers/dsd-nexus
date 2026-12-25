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

#include "dsf_layout.h"

#include <libsacd/sacd.h>
#include <libsautil/macros.h>
#include <libsautil/reverse.h>

#include <string.h>

#define BLOCK_SIZE ((uint32_t)DSF_BLOCK_SIZE_PER_CHANNEL)

void dsf_layout_init(dsf_layout_t *layout, uint32_t channels, uint32_t sample_rate,
                     uint32_t frames)
{
    const uint64_t channel_bytes = (uint64_t)frames * SACD_FRAME_SIZE_64;

    layout->channels = channels;
    layout->sample_rate = sample_rate;
    layout->frames = frames;
    layout->audio_size = (channel_bytes + BLOCK_SIZE - 1) / BLOCK_SIZE * BLOCK_SIZE * channels;
}

static uint8_t *put_tag(uint8_t *p, const char *tag)
{
    memcpy(p, tag, 4);
    return p + 4;
}

static uint8_t *put_le(uint8_t *p, uint64_t value, int bytes)
{
    for (int i = 0; i < bytes; i++) {
        *p++ = (uint8_t)(value >> (8 * i));
    }
    return p;
}

void dsf_layout_write_header(const dsf_layout_t *layout, uint64_t tag_size,
                             uint8_t header[DSF_HEADER_SIZE])
{
    /* Speaker layouts of the DSF specification, by number of channels */
    static const uint8_t channel_types[] = {0, 1, 2, 3, 4, 6, 7};
    const uint64_t tag_offset = dsf_layout_tag_offset(layout);
    uint8_t *p = header;

    p = put_tag(p, "DSD ");
    p = put_le(p, DSF_DSD_CHUNK_SIZE, 8);
    p = put_le(p, tag_offset + tag_size, 8);
    p = put_le(p, tag_size ? tag_offset : 0, 8);

    p = put_tag(p, "fmt ");
    p = put_le(p, DSF_FMT_CHUNK_SIZE, 8);
    p = put_le(p, 1, 4);    /* Format version */
    p = put_le(p, 0, 4);    /* Format: DSD raw */
    p = put_le(p, channel_types[layout->channels], 4);
    p = put_le(p, layout->channels, 4);
    p = put_le(p, layout->sample_rate, 4);
    p = put_le(p, 1, 4);    /* Bits per sample */
    p = put_le(p, (uint64_t)layout->frames * SACD_FRAME_SIZE_64 * 8, 8);
    p = put_le(p, BLOCK_SIZE, 4);
    p = put_le(p, 0, 4);

    p = put_tag(p, "data");
    put_le(p, 12 + layout->audio_size, 8);
}

void dsf_layout_find(const dsf_layout_t *layout, uint64_t audio_offset, dsf_run_t *run)
{
    const uint64_t group_size = (uint64_t)BLOCK_SIZE * layout->channels;
    const uint32_t in_group = (uint32_t)(audio_offset % group_size);
    const uint32_t in_block = in_group % BLOCK_SIZE;
    const uint64_t channel_byte = audio_offset / group_size * BLOCK_SIZE + in_block;

    run->channel = in_group / BLOCK_SIZE;
    run->frame = (uint32_t)(channel_byte / SACD_FRAME_SIZE_64);
    run->byte = (uint32_t)(channel_byte % SACD_FRAME_SIZE_64);
    run->count = SAMIN(BLOCK_SIZE - in_block, SACD_FRAME_SIZE_64 - run->byte);
}

void dsf_layout_copy(const dsf_layout_t *layout, const dsf_run_t *run, const uint8_t *frame,
                     uint32_t count, uint8_t *out)
{
    const uint32_t channels = layout->channels;
    const uint8_t *in = frame + (size_t)run->byte * channels + run->channel;

    /* DSF stores the first sample in the lowest bit, a disc in the highest */
    for (uint32_t i = 0; i < count; i++) {
        out[i] = ff_reverse[in[(size_t)i * channels]];
    }
}
