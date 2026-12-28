/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Frame reader for DST coded areas, where frames differ in size.
 * A sector holds up to seven packets. An audio packet can start a frame, and
 * the sector header then has the time code of that frame. The access list of
 * the area gives a first guess where a frame is; without a usable list, time
 * codes are bisected.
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

#include "sacd_dst_reader.h"

#include <stdbool.h>
#include <string.h>

#include <libsautil/mem.h>

#include "sacd_area_toc.h"
#include "sacd_specification.h"

/* The most sectors one frame can be spread over */
#define MAX_FRAME_SECTORS 16

/* Consecutive sectors in which no frame starts before a search calls it a hole in the disc */
#define MAX_EMPTY_SECTORS 64

#define MAX_PACKETS 7

typedef struct {
    sacd_frame_reader_t base;
    /* Where reading goes on after the last frame */
    bool next_known;
    uint32_t next_frame;
    uint32_t next_lsn;
} dst_reader_t;

typedef struct {
    audio_packet_data_type_t type;
    const uint8_t *data;
    uint32_t length;
    bool starts_frame;
    uint32_t frame;             /* If starts_frame */
    uint32_t frame_sectors;     /* If starts_frame; 0 if not stored */
} packet_t;

typedef struct {
    packet_t packets[MAX_PACKETS];
    uint32_t packet_count;
} sector_packets_t;

static bool parse_sector(const uint8_t *sector, sector_packets_t *parsed)
{
    const uint32_t packet_count = sector[0] >> 5;
    const uint32_t frame_start_count = sector[0] >> 2 & 7;
    const bool dst_coded = sector[0] & 1;
    const uint32_t frame_info_size = dst_coded ? 4 : 3;
    const uint8_t *packet_info = sector + 1;
    const uint8_t *frame_info = packet_info + (size_t)packet_count * 2;
    uint32_t offset = 1 + packet_count * 2 + frame_start_count * frame_info_size;
    uint32_t frame_starts = 0;

    /* Every audio sector has a packet; one without is a hole in the disc */
    if (packet_count == 0) {
        return false;
    }

    parsed->packet_count = packet_count;
    for (uint32_t i = 0; i < packet_count; i++) {
        const uint32_t info = (uint32_t)packet_info[i * 2] << 8 | packet_info[i * 2 + 1];
        packet_t *packet = &parsed->packets[i];

        packet->type = (audio_packet_data_type_t)(info >> 11 & 7);
        packet->length = info & 0x7FF;
        packet->data = sector + offset;
        offset += packet->length;
        if (offset > SACD_LSN_SIZE) {
            return false;
        }

        packet->starts_frame = info >> 15 && packet->type == DATA_TYPE_AUDIO;
        if (packet->starts_frame) {
            const uint8_t *entry = frame_info + (size_t)frame_starts * frame_info_size;
            const time_sacd_t time_code = {entry[0], entry[1], entry[2]};

            if (++frame_starts > frame_start_count) {
                return false;
            }
            packet->frame = time_to_frame(time_code);
            packet->frame_sectors = dst_coded ? entry[3] >> 2 & 0x1F : 0;
        }
    }
    return true;
}

static bool get_packets(sacd_frame_reader_t *self, uint32_t lsn, sector_packets_t *parsed)
{
    const uint8_t *sector = sacd_sector_window_get(&self->window, lsn);

    return sector && parse_sector(sector, parsed);
}

static const packet_t *first_frame_start(const sector_packets_t *parsed)
{
    for (uint32_t i = 0; i < parsed->packet_count; i++) {
        if (parsed->packets[i].starts_frame) {
            return &parsed->packets[i];
        }
    }
    return NULL;
}

static const packet_t *find_frame_start(const sector_packets_t *parsed, uint32_t frame)
{
    for (uint32_t i = 0; i < parsed->packet_count; i++) {
        if (parsed->packets[i].starts_frame && parsed->packets[i].frame == frame) {
            return &parsed->packets[i];
        }
    }
    return NULL;
}

/* Finds the first sector from lsn on in which any frame starts */
static int next_frame_start(sacd_frame_reader_t *self, uint32_t lsn, uint32_t last_lsn,
                            sector_packets_t *parsed, uint32_t *found_lsn)
{
    int ret = SACD_FRAME_READER_ERR_NOT_FOUND;

    for (uint32_t i = 0; i < MAX_EMPTY_SECTORS && lsn <= last_lsn; i++, lsn++) {
        if (!get_packets(self, lsn, parsed)) {
            ret = SACD_FRAME_READER_ERR_IO;
        } else if (first_frame_start(parsed)) {
            *found_lsn = lsn;
            return SACD_FRAME_READER_OK;
        }
    }
    return ret;
}

/* Finds the sector in which a frame starts by looking at every sector in a range */
static int scan_for_frame(sacd_frame_reader_t *self, uint32_t frame, uint32_t first_lsn,
                          uint32_t last_lsn, uint32_t *found_lsn, uint32_t *frame_sectors)
{
    uint32_t lsn = first_lsn;

    for (;;) {
        sector_packets_t parsed;
        const packet_t *packet;
        int ret = next_frame_start(self, lsn, last_lsn, &parsed, &lsn);

        if (ret != SACD_FRAME_READER_OK) {
            return ret;
        }
        packet = find_frame_start(&parsed, frame);
        if (packet) {
            *found_lsn = lsn;
            *frame_sectors = packet->frame_sectors;
            return SACD_FRAME_READER_OK;
        }
        if (first_frame_start(&parsed)->frame > frame || lsn == last_lsn) {
            return SACD_FRAME_READER_ERR_NOT_FOUND;
        }
        lsn++;
    }
}

/*
 * Finds a frame by halving the area. A hole in the disc does not tell on which side of it the
 * frame is, so the caller chooses.
 */
static int search_for_frame(sacd_frame_reader_t *self, uint32_t frame, bool behind_holes,
                            uint32_t *found_lsn, uint32_t *frame_sectors)
{
    uint32_t first_lsn = self->area->track_area_start;
    uint32_t last_lsn = self->window.last_lsn;

    if (first_lsn > last_lsn) {
        return SACD_FRAME_READER_ERR_NOT_FOUND;
    }

    while (last_lsn - first_lsn > 2 * MAX_FRAME_SECTORS) {
        const uint32_t middle = first_lsn + (last_lsn - first_lsn) / 2;
        sector_packets_t parsed;
        uint32_t lsn;

        if (next_frame_start(self, middle, last_lsn, &parsed, &lsn) == SACD_FRAME_READER_OK) {
            if (first_frame_start(&parsed)->frame > frame) {
                last_lsn = middle - 1;
            } else {
                first_lsn = lsn;
            }
        } else if (behind_holes && last_lsn - middle >= MAX_EMPTY_SECTORS) {
            first_lsn = middle + MAX_EMPTY_SECTORS;
        } else {
            last_lsn = middle - 1;
        }
    }
    return scan_for_frame(self, frame, first_lsn, last_lsn, found_lsn, frame_sectors);
}

static int find_frame(sacd_frame_reader_t *self, uint32_t frame, uint32_t *found_lsn,
                      uint32_t *frame_sectors)
{
    uint32_t first_lsn, last_lsn;

    if (sacd_area_toc_get_access_list_range(self->area, frame, &first_lsn, &last_lsn) &&
        scan_for_frame(self, frame, first_lsn, last_lsn, found_lsn, frame_sectors) ==
            SACD_FRAME_READER_OK) {
        return SACD_FRAME_READER_OK;
    }

    if (search_for_frame(self, frame, false, found_lsn, frame_sectors) == SACD_FRAME_READER_OK) {
        return SACD_FRAME_READER_OK;
    }
    return search_for_frame(self, frame, true, found_lsn, frame_sectors);
}

/* Copies the packets of a frame, up to the start of the next one */
static int extract_frame(dst_reader_t *self, uint32_t frame, uint32_t first_lsn,
                         audio_packet_data_type_t data_type, uint8_t *data, uint32_t *length)
{
    const uint32_t capacity = *length;
    const uint32_t area_end = self->base.area->track_area_end;
    uint32_t frame_sectors = 0;
    uint32_t sectors_seen = 0;
    uint32_t written = 0;
    bool started = false;
    bool ended = false;

    *length = 0;
    /* A frame that ends with its last sector is followed by one more, with the next start */
    while (!ended && sectors_seen <= MAX_FRAME_SECTORS && first_lsn + sectors_seen <= area_end) {
        const uint32_t lsn = first_lsn + sectors_seen;
        sector_packets_t parsed;

        if (!get_packets(&self->base, lsn, &parsed)) {
            if (!started) {
                return SACD_FRAME_READER_ERR_IO;
            }
            if (frame_sectors == 0) {
                return SACD_FRAME_READER_ERR_INCOMPLETE;
            }
            break;
        }
        sectors_seen++;

        for (uint32_t i = 0; i < parsed.packet_count && !ended; i++) {
            const packet_t *packet = &parsed.packets[i];

            if (packet->starts_frame && started) {
                self->next_known = true;
                self->next_frame = packet->frame;
                self->next_lsn = lsn;
                ended = true;
                break;
            }
            if (packet->starts_frame && packet->frame == frame) {
                started = true;
                frame_sectors = packet->frame_sectors;
            }

            if (started && packet->type == data_type) {
                if (packet->length > capacity - written) {
                    return SACD_FRAME_READER_ERR_BUFFER_TOO_SMALL;
                }
                memcpy(data + written, packet->data, packet->length);
                written += packet->length;
            }
        }

        if (!started) {
            return SACD_FRAME_READER_ERR_NOT_FOUND;
        }
    }

    if (sectors_seen < frame_sectors) {
        return SACD_FRAME_READER_ERR_INCOMPLETE;
    }
    *length = written;
    return SACD_FRAME_READER_OK;
}

static int dst_read_frame(sacd_frame_reader_t *reader, uint32_t frame,
                          audio_packet_data_type_t data_type, uint8_t *data, uint32_t *length)
{
    dst_reader_t *self = (dst_reader_t *)reader;
    const uint32_t capacity = *length;
    uint32_t lsn, frame_sectors;
    int ret;

    if (self->next_known && self->next_frame == frame) {
        self->next_known = false;
        return extract_frame(self, frame, self->next_lsn, data_type, data, length);
    }

    self->next_known = false;
    *length = 0;
    ret = find_frame(reader, frame, &lsn, &frame_sectors);
    if (ret != SACD_FRAME_READER_OK) {
        return ret;
    }
    *length = capacity;
    return extract_frame(self, frame, lsn, data_type, data, length);
}

static int dst_get_sectors(sacd_frame_reader_t *self, uint32_t frame, uint32_t *start_sector,
                           int *sector_count)
{
    uint32_t frame_sectors;
    const int ret = find_frame(self, frame, start_sector, &frame_sectors);

    if (ret == SACD_FRAME_READER_OK) {
        *sector_count = frame_sectors > 0 ? (int)frame_sectors : 1;
    }
    return ret;
}

static const sacd_frame_reader_ops_t dst_reader_ops = {
    .get_sectors = dst_get_sectors,
    .read_frame = dst_read_frame,
};

sacd_frame_reader_t *sacd_dst_reader_alloc(void)
{
    dst_reader_t *self = (dst_reader_t *)sa_calloc(1, sizeof(*self));

    if (!self) {
        return NULL;
    }
    self->base.ops = &dst_reader_ops;
    return &self->base;
}
