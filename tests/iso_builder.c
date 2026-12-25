/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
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

/**
 * @file iso_builder.c
 * @brief Builds small SACD images in memory, for tests to read and to damage
 */

#include "iso_builder.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sacd_specification.h"

#define FIRST_AREA_LSN (ISO_MASTER_TOC_LSN + 3 * ISO_MASTER_TOC_STEP + 4)
#define MAX_PACKETS 7
#define MAX_PACKET_SIZE 2045

const iso_track_t iso_default_tracks[2] = {
    {.pause = 0, .frames = 40, .title = "First track", .performer = "First performer"},
    {.pause = 5, .frames = 35, .title = "Second track", .performer = "Second performer",
     .index2 = 20},
};

typedef struct {
    bool starts_frame;
    int type;
    uint32_t frame;
    uint32_t size;
} packet_t;

typedef struct {
    packet_t packets[MAX_PACKETS];
    uint32_t packet_count;
    uint32_t used;              /* Bytes, including the headers */
    uint32_t data_size;
    uint8_t data[ISO_SECTOR];
} audio_sector_t;

typedef struct {
    audio_sector_t *sectors;
    uint32_t count;
    uint32_t capacity;
} audio_t;

static void *checked(void *memory)
{
    if (!memory) {
        fprintf(stderr, "iso_builder: out of memory\n");
        abort();
    }
    return memory;
}

static void put16(uint8_t *out, uint32_t value)
{
    out[0] = (uint8_t)(value >> 8);
    out[1] = (uint8_t)value;
}

static void put32(uint8_t *out, uint32_t value)
{
    put16(out, value >> 16);
    put16(out + 2, value);
}

/* The fields are packed, so they are only accessed as bytes */
#define put_field16(field, value) put16((uint8_t *)(void *)(field), (value))
#define put_field32(field, value) put32((uint8_t *)(void *)(field), (value))

uint8_t *iso_sector(const iso_image_t *image, uint32_t lsn)
{
    if (lsn >= image->sectors) {
        fprintf(stderr, "iso_builder: no sector %u\n", lsn);
        abort();
    }
    return image->data + (size_t)lsn * ISO_SECTOR;
}

static uint32_t append_sectors(iso_image_t *image, uint32_t count)
{
    const uint32_t first = image->sectors;

    image->sectors += count;
    image->data = checked(realloc(image->data, (size_t)image->sectors * ISO_SECTOR));
    memset(image->data + (size_t)first * ISO_SECTOR, 0, (size_t)count * ISO_SECTOR);
    return first;
}

/* ---- Audio ---- */

static audio_sector_t *next_audio_sector(audio_t *audio)
{
    if (audio->count == audio->capacity) {
        audio->capacity = audio->capacity ? audio->capacity * 2 : 64;
        audio->sectors =
            checked(realloc(audio->sectors, audio->capacity * sizeof(*audio->sectors)));
    }
    memset(&audio->sectors[audio->count], 0, sizeof(*audio->sectors));
    audio->sectors[audio->count].used = 1;
    return &audio->sectors[audio->count++];
}

static void add_packets(audio_t *audio, uint32_t frame, int type, bool starts_frame,
                        const uint8_t *data, size_t size)
{
    while (size > 0) {
        audio_sector_t *sector = audio->count ? &audio->sectors[audio->count - 1]
                                              : next_audio_sector(audio);
        const uint32_t overhead = starts_frame ? 6 : 2;
        uint32_t room;
        packet_t *packet;

        if (sector->packet_count == MAX_PACKETS || sector->used + overhead >= ISO_SECTOR) {
            sector = next_audio_sector(audio);
        }
        room = ISO_SECTOR - sector->used - overhead;
        room = room > MAX_PACKET_SIZE ? MAX_PACKET_SIZE : room;
        room = room > size ? (uint32_t)size : room;

        packet = &sector->packets[sector->packet_count++];
        packet->starts_frame = starts_frame;
        packet->type = type;
        packet->frame = frame;
        packet->size = room;
        memcpy(sector->data + sector->data_size, data, room);
        sector->data_size += room;
        sector->used += overhead + room;

        data += room;
        size -= room;
        starts_frame = false;
    }
}

static void write_dst_sector(uint8_t *out, const audio_sector_t *sector, int channels,
                             const uint32_t *frame_sectors)
{
    uint8_t *packet_info = out + 1;
    uint8_t *frame_info = packet_info + sector->packet_count * 2;
    uint32_t frame_starts = 0;

    for (uint32_t i = 0; i < sector->packet_count; i++) {
        const packet_t *packet = &sector->packets[i];

        put16(packet_info + i * 2, (uint32_t)packet->starts_frame << 15 |
                                       (uint32_t)packet->type << 11 | packet->size);
        if (packet->starts_frame) {
            const time_sacd_t time = frame_to_time(packet->frame);

            memcpy(frame_info, &time, sizeof(time));
            frame_info[3] = (uint8_t)(frame_sectors[packet->frame] << 2 |
                                      (channels == 6 ? 2 : channels == 5 ? 1 : 0));
            frame_info += 4;
            frame_starts++;
        }
    }
    out[0] = (uint8_t)(sector->packet_count << 5 | frame_starts << 2 | 1);
    memcpy(frame_info, sector->data, sector->data_size);
}

static void write_dst(iso_image_t *image, const iso_area_t *area, iso_area_layout_t *layout,
                      uint32_t *frame_lsns)
{
    uint8_t *data = checked(malloc(SACD_MAX_DST_SIZE + (size_t)area->supplementary_size));
    uint32_t *frame_sectors = checked(calloc(layout->total_frames, sizeof(*frame_sectors)));
    audio_t audio = {NULL, 0, 0};

    for (uint32_t frame = 0; frame < layout->total_frames; frame++) {
        const size_t size = area->get_frame(area->opaque, frame, data);

        add_packets(&audio, frame, DATA_TYPE_AUDIO, true, data, size);
        if (area->supplementary_size > 0) {
            memset(data, 0x5A, area->supplementary_size);
            add_packets(&audio, frame, DATA_TYPE_SUPPLEMENTARY, false, data,
                        area->supplementary_size);
        }
    }

    for (uint32_t s = 0; s < audio.count; s++) {
        for (uint32_t i = 0; i < audio.sectors[s].packet_count; i++) {
            const packet_t *packet = &audio.sectors[s].packets[i];

            if (packet->starts_frame) {
                frame_lsns[packet->frame] = layout->audio_start + s;
            }
            frame_sectors[packet->frame] =
                layout->audio_start + s - frame_lsns[packet->frame] + 1;
        }
    }

    append_sectors(image, audio.count);
    for (uint32_t s = 0; s < audio.count; s++) {
        write_dst_sector(iso_sector(image, layout->audio_start + s), &audio.sectors[s],
                         area->channels, frame_sectors);
    }
    free(audio.sectors);
    free(frame_sectors);
    free(data);
}

/* Three frames in 14 or 16 sectors, at a fixed place in each */
static void write_dsd(iso_image_t *image, const iso_area_t *area, iso_area_layout_t *layout,
                      uint32_t *frame_lsns)
{
    const bool in_14 = area->format == FRAME_FORMAT_DSD_3_IN_14;
    const uint32_t group = in_14 ? 14 : 16;
    const uint32_t payload = in_14 ? 2016 : 1764;
    const uint32_t offset = ISO_SECTOR - payload;
    uint8_t *data = checked(malloc(SACD_MAX_DST_SIZE));

    append_sectors(image, (layout->total_frames + 2) / 3 * group);
    for (uint32_t frame = 0; frame < layout->total_frames; frame++) {
        const size_t size = area->get_frame(area->opaque, frame, data);
        size_t position = (size_t)(frame % 3) * size;

        frame_lsns[frame] =
            layout->audio_start + frame / 3 * group + (uint32_t)(position / payload);
        for (size_t i = 0; i < size; i++, position++) {
            const uint32_t lsn =
                layout->audio_start + frame / 3 * group + (uint32_t)(position / payload);

            iso_sector(image, lsn)[offset + position % payload] = data[i];
        }
    }
    free(data);
}

/* ---- Tables of contents ---- */

static void put_text_channels(text_channels_t *channels, const iso_disc_t *disc)
{
    channels->text_channel_count = (uint8_t)disc->text_channels;
    memcpy(&channels->info[0].language_code, "en", 2);
    channels->info[0].character_set_code = disc->charset;
    if (disc->text_channels > 1) {
        memcpy(&channels->info[1].language_code, "ja", 2);
        channels->info[1].character_set_code = CHAR_SET_RIS506;
    }
}

static uint32_t put_track_text(uint8_t *texts, uint32_t position, uint8_t *pointer,
                               const char *const *strings, const uint8_t *types, int count)
{
    uint8_t *item_count = texts + position;

    for (int i = 0; i < count; i++) {
        const size_t size = strings[i] ? strlen(strings[i]) + 1 : 0;

        if (size == 0) {
            continue;
        }
        if (*item_count == 0) {
            put16(pointer, position);
            position += 4;
        }
        if (position + 2 + size > ISO_AREA_TEXT_SECTORS * ISO_SECTOR) {
            fprintf(stderr, "iso_builder: too many texts\n");
            abort();
        }
        (*item_count)++;
        texts[position] = types[i];
        texts[position + 1] = 0x20;
        memcpy(texts + position + 2, strings[i], size);
        position = (position + 2 + (uint32_t)size + 3) & ~3u;
    }
    return position;
}

static void write_track_texts(uint8_t *texts, const iso_disc_t *disc, const iso_area_t *area)
{
    static const uint8_t types[2] = {TRACK_TYPE_TITLE, TRACK_TYPE_PERFORMER};
    uint8_t *pointers = texts + 8;
    uint32_t position =
        (8 + (uint32_t)(disc->text_channels * area->track_count) * 2 + 3) & ~3u;

    memcpy(texts, "SACDTTxt", 8);
    for (int channel = 0; channel < disc->text_channels; channel++) {
        for (int i = 0; i < area->track_count; i++) {
            const iso_track_t *track = &area->tracks[i];
            const char *first[2] = {track->title, track->performer};
            const char *second[1] = {track->title2};

            position = put_track_text(texts, position, pointers, channel ? second : first,
                                      types, channel ? 1 : 2);
            pointers += 2;
        }
    }
}

static void write_tracks(uint8_t *toc, const iso_area_t *area, const uint32_t *frame_lsns)
{
    track_list_1_t *lsns = (track_list_1_t *)(toc + ISO_AREA_TRACK_LSNS * ISO_SECTOR);
    track_list_2_t *times = (track_list_2_t *)(toc + ISO_AREA_TRACK_TIMES * ISO_SECTOR);
    uint8_t *codes = toc + ISO_AREA_CODES * ISO_SECTOR;
    uint8_t *indexes = toc + ISO_AREA_INDEX_LIST * ISO_SECTOR;
    uint32_t index_position = 8 + ISO_MAX_TRACKS * 2 + 6;
    uint32_t frame = 0;

    memcpy(toc + ISO_AREA_TRACK_LSNS * ISO_SECTOR, "SACDTRL1", 8);
    memcpy(toc + ISO_AREA_TRACK_TIMES * ISO_SECTOR, "SACDTRL2", 8);
    memcpy(codes, "SACD_IGL", 8);
    memcpy(indexes, "SACD_Ind", 8);

    for (int i = 0; i < area->track_count; i++) {
        const iso_track_t *track = &area->tracks[i];
        char isrc[24];

        frame += track->pause;
        times->info_1[i].track_start_time_code = frame_to_time(frame);
        times->info_2[i].track_time_length = frame_to_time(track->frames);
        put_field32(&lsns->track_start_lsn[i], frame_lsns[frame]);
        put_field32(&lsns->track_length[i],
                    frame_lsns[frame + track->frames - 1] - frame_lsns[frame] + 1);
        /* The codes go on after the signature, across the end of the sector */
        snprintf(isrc, sizeof(isrc), "NLTST26%05d", i + 1);
        if (i < ISRC_FIRST_SECTOR_COUNT) {
            memcpy(codes + 8 + i * 12, isrc, 12);
        } else {
            memcpy(codes + ISO_SECTOR + (i - ISRC_FIRST_SECTOR_COUNT) * 12, isrc, 12);
        }

        if (track->index2 > 0) {
            const time_sacd_t time = frame_to_time(frame + track->index2);

            put16(indexes + 8 + i * 2, index_position);
            indexes[index_position] = 1;
            memcpy(indexes + index_position + 1, &time, sizeof(time));
            index_position += 4;
        }
        frame += track->frames;
    }
}

static void write_access_list(uint8_t *list, const iso_area_layout_t *layout,
                              const uint32_t *frame_lsns)
{
    const uint32_t count = (layout->total_frames + ISO_ACCESS_STEP - 1) / ISO_ACCESS_STEP;

    memcpy(list, "SACD_ACC", 8);
    put16(list + 8, count);
    list[10] = ISO_ACCESS_STEP;
    for (uint32_t i = 0; i < count; i++) {
        uint8_t *entry = list + 16 + (size_t)i * 5;
        const uint32_t lsn = frame_lsns[i * ISO_ACCESS_STEP];

        /* A frame of the step is at most all of the step away from an even spread */
        put16(entry, 16 * ISO_ACCESS_STEP);
        entry[2] = (uint8_t)(lsn >> 16);
        put16(entry + 3, lsn);
    }
}

static void write_area_toc(iso_image_t *image, const iso_disc_t *disc, const iso_area_t *area,
                           const iso_area_layout_t *layout, const uint32_t *frame_lsns)
{
    uint8_t *toc = iso_sector(image, layout->toc[0]);
    area_data_t *data = (area_data_t *)toc;

    memcpy(toc, area->channels == 2 ? "TWOCHTOC" : "MULCHTOC", 8);
    data->version.major = 1;
    data->version.minor = 20;
    put_field16(&data->area_toc_length, ISO_AREA_SECTORS);
    data->fs_code = 4;
    data->frame_format = (uint8_t)area->format & 15;
    data->channel_count = (uint8_t)area->channels;
    data->loudspeaker_config = area->channels == 6 ? 4 : area->channels == 5 ? 3 : 0;
    data->max_available_channels = (uint8_t)area->channels;
    data->total_area_play_time = frame_to_time(layout->total_frames);
    data->track_count = (uint8_t)area->track_count;
    put_field32(&data->track_area_start_address, layout->audio_start);
    put_field32(&data->track_area_end_address, layout->audio_end);
    put_text_channels(&data->text_channels, disc);
    put_field16(&data->track_text_ptr, ISO_AREA_TEXTS);
    put_field16(&data->index_list_ptr, ISO_AREA_INDEX_LIST);
    put_field16(&data->access_list_ptr, ISO_AREA_ACCESS_LIST);

    write_tracks(toc, area, frame_lsns);
    write_access_list(toc + ISO_AREA_ACCESS_LIST * ISO_SECTOR, layout, frame_lsns);
    write_track_texts(toc + ISO_AREA_TEXTS * ISO_SECTOR, disc, area);
    memcpy(iso_sector(image, layout->toc[1]), toc, (size_t)ISO_AREA_SECTORS * ISO_SECTOR);
}

static void build_area(iso_image_t *image, const iso_disc_t *disc, const iso_area_t *area,
                       iso_area_layout_t *layout)
{
    uint32_t *frame_lsns;

    if (area->channels == 0) {
        return;
    }
    for (int i = 0; i < area->track_count; i++) {
        layout->total_frames += area->tracks[i].pause + area->tracks[i].frames;
    }

    frame_lsns = checked(calloc(layout->total_frames, sizeof(*frame_lsns)));
    layout->toc[0] = append_sectors(image, ISO_AREA_SECTORS);
    layout->audio_start = image->sectors;
    if (area->format == FRAME_FORMAT_DST) {
        write_dst(image, area, layout, frame_lsns);
    } else {
        write_dsd(image, area, layout, frame_lsns);
    }
    layout->audio_end = image->sectors - 1;
    layout->toc[1] = append_sectors(image, ISO_AREA_SECTORS);
    write_area_toc(image, disc, area, layout, frame_lsns);
    free(frame_lsns);
}

static void write_master_toc(iso_image_t *image, const iso_disc_t *disc)
{
    uint8_t *toc = iso_sector(image, ISO_MASTER_TOC_LSN);
    master_toc_0_t *data = (master_toc_0_t *)toc;

    memcpy(toc, "SACDMTOC", 8);
    data->version.major = 1;
    data->version.minor = 20;
    put_field16(&data->album.album_set_size, disc->disc_count);
    put_field16(&data->album.album_sequence_number, disc->disc_number);
    memcpy(data->album.album_catalog_number, "TEST-0001", 9);
    memcpy(data->disc.disc_catalog_number, "TEST-0001", 9);
    data->album.album_genre[0].genre_table = CATEGORY_GENERAL;
    put_field16(&data->album.album_genre[0].genre_index, 14);
    put_field32(&data->disc.stereo_toc_1_lsn, image->stereo.toc[0]);
    put_field32(&data->disc.stereo_toc_2_lsn, image->stereo.toc[1]);
    put_field32(&data->disc.mc_toc_1_lsn, image->multichannel.toc[0]);
    put_field32(&data->disc.mc_toc_2_lsn, image->multichannel.toc[1]);
    put_field16(&data->disc.stereo_toc_length, image->stereo.toc[0] ? ISO_AREA_SECTORS : 0);
    put_field16(&data->disc.mc_toc_length, image->multichannel.toc[0] ? ISO_AREA_SECTORS : 0);
    put_field16(&data->disc.disc_date.year, 2004);
    data->disc.disc_date.month = 5;
    data->disc.disc_date.day = 6;
    put_text_channels(&data->text_channels, disc);

    for (int channel = 0; channel < MAX_TEXT_CHANNEL_COUNT; channel++) {
        uint8_t *sector = toc + (size_t)(1 + channel) * ISO_SECTOR;
        master_text_t *text = (master_text_t *)sector;

        memcpy(sector, "SACDText", 8);
        if (channel == 0 && disc->album_title) {
            put_field16(&text->album_title_ptr, 64);
            strcpy((char *)sector + 64, disc->album_title);
        }
        if (channel == 0 && disc->album_artist) {
            put_field16(&text->album_artist_ptr, 1024);
            strcpy((char *)sector + 1024, disc->album_artist);
        }
    }
    memcpy(toc + 9 * ISO_SECTOR, "SACD_Man", 8);

    for (uint32_t copy = 1; copy < 3; copy++) {
        memcpy(iso_sector(image, ISO_MASTER_TOC_LSN + copy * ISO_MASTER_TOC_STEP), toc,
               (size_t)ISO_MASTER_TOC_STEP * ISO_SECTOR);
    }
}

void iso_build(const iso_disc_t *disc, iso_image_t *image)
{
    memset(image, 0, sizeof(*image));
    append_sectors(image, FIRST_AREA_LSN);
    build_area(image, disc, &disc->stereo, &image->stereo);
    build_area(image, disc, &disc->multichannel, &image->multichannel);
    write_master_toc(image, disc);
}

void iso_free(iso_image_t *image)
{
    free(image->data);
    memset(image, 0, sizeof(*image));
}

bool iso_write(const iso_image_t *image, const char *path, int header, int trailer)
{
    static const uint8_t filler[16] = {0};
    FILE *file = fopen(path, "wb");
    bool ok = file != NULL;

    for (uint32_t lsn = 0; ok && lsn < image->sectors; lsn++) {
        ok = fwrite(filler, 1, (size_t)header, file) == (size_t)header &&
             fwrite(iso_sector(image, lsn), 1, ISO_SECTOR, file) == ISO_SECTOR &&
             fwrite(filler, 1, (size_t)trailer, file) == (size_t)trailer;
    }
    if (file && fclose(file) != 0) {
        ok = false;
    }
    return ok;
}

/* ---- Ready-made contents ---- */

size_t iso_pattern_frame(void *opaque, uint32_t frame, uint8_t *data)
{
    const iso_area_t *area = opaque;
    size_t size = (size_t)area->channels * SACD_FRAME_SIZE_64;
    uint32_t state = frame * 2654435761u + (uint32_t)area->channels;

    if (area->format == FRAME_FORMAT_DST) {
        /* As on real discs, compressed frames all have another size */
        size = size / 4 + state % (size / 2);
    }
    for (size_t i = 0; i < size; i++) {
        state = state * 1664525u + 1013904223u;
        data[i] = (uint8_t)(state >> 24);
    }
    return size;
}

void iso_default_disc(iso_disc_t *disc, frame_format_t stereo_format)
{
    memset(disc, 0, sizeof(*disc));
    disc->album_title = "Test album";
    disc->album_artist = "Test artist";
    disc->charset = CHAR_SET_ISO8859_1;
    disc->text_channels = 1;
    disc->disc_number = 1;
    disc->disc_count = 1;
    disc->stereo.channels = 2;
    disc->stereo.format = stereo_format;
    disc->stereo.tracks = iso_default_tracks;
    disc->stereo.track_count = 2;
    disc->stereo.get_frame = iso_pattern_frame;
    disc->stereo.opaque = &disc->stereo;
}
