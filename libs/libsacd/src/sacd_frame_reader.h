/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Extracts the audio frames of a track area.
 * The reader for DST coded areas searches variable-size frames, the one for
 * plain DSD computes where a frame is.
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

#ifndef LIBSACD_SACD_FRAME_READER_H
#define LIBSACD_SACD_FRAME_READER_H

#include <libsacd/sacd.h>

#include "sacd_input.h"
#include "sacd_sector_window.h"

typedef enum sacd_frame_reader_error {
    SACD_FRAME_READER_OK                   =  0,
    SACD_FRAME_READER_ERR_IO               = -1,
    SACD_FRAME_READER_ERR_NOT_FOUND        = -2,
    SACD_FRAME_READER_ERR_INCOMPLETE       = -3,   /**< The frame starts, but its end is missing */
    SACD_FRAME_READER_ERR_BUFFER_TOO_SMALL = -4,
    SACD_FRAME_READER_ERR_SOURCE_LOST      = -5
} sacd_frame_reader_error_t;

typedef struct sacd_frame_reader sacd_frame_reader_t;

typedef struct sacd_frame_reader_ops {
    int (*get_sectors)(sacd_frame_reader_t *self, uint32_t frame, uint32_t *start_sector,
                       int *sector_count);
    int (*read_frame)(sacd_frame_reader_t *self, uint32_t frame,
                      audio_packet_data_type_t data_type, uint8_t *data, uint32_t *length);
} sacd_frame_reader_ops_t;

struct sacd_frame_reader {
    const sacd_frame_reader_ops_t *ops;
    const area_toc_t *area;
    sacd_sector_window_t window;
};

/**
 * @brief Create the reader for the frame format of an area.
 *
 * @param area  Must outlive the reader
 * @return NULL if there is no memory
 */
sacd_frame_reader_t *sacd_frame_reader_create(const area_toc_t *area, sacd_input_t *input);

void sacd_frame_reader_destroy(sacd_frame_reader_t *reader);

/** @brief Get the first sector of a frame and the number of sectors it is spread over. */
static inline int sacd_frame_reader_get_sectors(sacd_frame_reader_t *reader, uint32_t frame,
                                                uint32_t *start_sector, int *sector_count)
{
    return reader->ops->get_sectors(reader, frame, start_sector, sector_count);
}

/**
 * @brief Read the data of one type that belongs to a frame.
 *
 * @param[in,out] length  Room in data; receives the bytes written, 0 on failure
 */
static inline int sacd_frame_reader_read_frame(sacd_frame_reader_t *reader, uint32_t frame,
                                               audio_packet_data_type_t data_type, uint8_t *data,
                                               uint32_t *length)
{
    const int ret = reader->ops->read_frame(reader, frame, data_type, data, length);

    return ret != SACD_FRAME_READER_OK && reader->window.lost ? SACD_FRAME_READER_ERR_SOURCE_LOST
                                                              : ret;
}

#endif /* LIBSACD_SACD_FRAME_READER_H */
