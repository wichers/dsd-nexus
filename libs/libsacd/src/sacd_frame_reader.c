/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Selects the frame reader for an area.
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

#include "sacd_frame_reader.h"

#include <libsautil/mem.h>

#include "sacd_area_toc.h"
#include "sacd_dsd_reader.h"
#include "sacd_dst_reader.h"

sacd_frame_reader_t *sacd_frame_reader_create(const area_toc_t *area, sacd_input_t *input)
{
    const bool dst = area->frame_format == FRAME_FORMAT_DST;
    sacd_frame_reader_t *reader = dst ? sacd_dst_reader_alloc() : sacd_dsd_reader_alloc();

    if (!reader) {
        return NULL;
    }

    reader->area = area;
    /* Only DST coded areas are encrypted on the disc, up to the end of the area */
    if (!sacd_sector_window_init(&reader->window, input, dst ? area->track_area_end : UINT32_MAX,
                                 dst)) {
        sa_free(reader);
        return NULL;
    }
    return reader;
}

void sacd_frame_reader_destroy(sacd_frame_reader_t *reader)
{
    if (reader) {
        sacd_sector_window_free(&reader->window);
        sa_free(reader);
    }
}
