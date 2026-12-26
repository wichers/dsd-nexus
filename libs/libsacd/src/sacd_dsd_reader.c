/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Frame reader for plain DSD, with a fixed number of sectors per group of frames.
 * The audio of three stereo frames runs on through 14 or 16 sectors. Each
 * sector has the same number of audio bytes behind a header that needs no
 * parsing, so a byte position gives the sector.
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

#include "sacd_dsd_reader.h"

#include <string.h>

#include <libsautil/mem.h>

#include "sacd_area_toc.h"
#include "sacd_specification.h"

#define FRAMES_PER_GROUP 3
#define STEREO_FRAME_SIZE (SACD_FRAME_SIZE_64 * 2)

typedef struct {
    uint32_t sectors_per_group;
    uint32_t audio_offset;
    uint32_t audio_size;
} fixed_layout_t;

static const fixed_layout_t layout_3_in_14 = {14, 32, 2016};
static const fixed_layout_t layout_3_in_16 = {16, 284, 1764};

typedef struct {
    uint32_t lsn;
    uint32_t offset;    /* In the audio bytes of that sector */
} audio_position_t;

static const fixed_layout_t *get_layout(const sacd_frame_reader_t *self)
{
    return self->area->frame_format == FRAME_FORMAT_DSD_3_IN_14 ? &layout_3_in_14
                                                                : &layout_3_in_16;
}

static audio_position_t find_frame(const sacd_frame_reader_t *self, uint32_t frame)
{
    const fixed_layout_t *layout = get_layout(self);
    const uint32_t byte = frame % FRAMES_PER_GROUP * STEREO_FRAME_SIZE;
    audio_position_t position;

    position.lsn = self->area->track_area_start +
                   frame / FRAMES_PER_GROUP * layout->sectors_per_group +
                   byte / layout->audio_size;
    position.offset = byte % layout->audio_size;
    return position;
}

static int dsd_get_sectors(sacd_frame_reader_t *self, uint32_t frame, uint32_t *start_sector,
                           int *sector_count)
{
    const fixed_layout_t *layout = get_layout(self);
    const audio_position_t position = find_frame(self, frame);

    *start_sector = position.lsn;
    *sector_count = (int)((position.offset + STEREO_FRAME_SIZE + layout->audio_size - 1) /
                          layout->audio_size);
    return SACD_FRAME_READER_OK;
}

static int dsd_read_frame(sacd_frame_reader_t *self, uint32_t frame,
                          audio_packet_data_type_t data_type, uint8_t *data, uint32_t *length)
{
    const fixed_layout_t *layout = get_layout(self);
    const uint32_t capacity = *length;
    audio_position_t position = find_frame(self, frame);
    uint32_t written = 0;

    *length = 0;
    if (data_type != DATA_TYPE_AUDIO) {
        return SACD_FRAME_READER_OK;
    }
    if (capacity < STEREO_FRAME_SIZE) {
        return SACD_FRAME_READER_ERR_BUFFER_TOO_SMALL;
    }

    while (written < STEREO_FRAME_SIZE) {
        const uint8_t *sector = sacd_sector_window_get(&self->window, position.lsn);
        uint32_t count = layout->audio_size - position.offset;

        if (!sector) {
            return SACD_FRAME_READER_ERR_IO;
        }
        if (count > STEREO_FRAME_SIZE - written) {
            count = STEREO_FRAME_SIZE - written;
        }
        memcpy(data + written, sector + layout->audio_offset + position.offset, count);
        written += count;
        position.lsn++;
        position.offset = 0;
    }

    *length = written;
    return SACD_FRAME_READER_OK;
}

static const sacd_frame_reader_ops_t dsd_reader_ops = {
    .get_sectors = dsd_get_sectors,
    .read_frame = dsd_read_frame,
};

sacd_frame_reader_t *sacd_dsd_reader_alloc(void)
{
    sacd_frame_reader_t *self = (sacd_frame_reader_t *)sa_calloc(1, sizeof(*self));

    if (self) {
        self->ops = &dsd_reader_ops;
    }
    return self;
}
