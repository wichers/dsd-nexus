/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Implementation of Super Audio CD Area Table of Contents (Area TOC) Management
 * This file implements the complete Area TOC parser and accessor functions for SACD discs.
 * It handles reading and parsing all Area TOC structures defined in the SACD specification,
 * including:
 * - Area_TOC_0: Main area metadata (format, channels, track count, text channels)
 * - Track_List_1: Track start addresses and sector lengths
 * - Track_List_2: Track start times, playing times, and flags
 * - ISRC_and_Genre_List: ISRC codes and genre classifications for all tracks
 * - Access_List: Frame address lookup table for DST-coded audio seeking
 * - Track_Text: Multi-language text metadata (titles, performers, composers, etc.)
 * - Index_List: Sub-track index points
 * The implementation:
 * 1. Reads Area TOC sectors from disc using the provided read object
 * 2. Validates all structure signatures
 * 3. Converts multi-byte fields from big-endian to host byte order
 * 4. Converts text from disc character sets to UTF-8
 * 5. Builds index arrays for efficient track and frame lookup
 * 6. Initializes the appropriate audio data reader (DST or DSD) based on frame format
 * @see sacd_specification.h for Area TOC structure definitions
 * @see sacd_area_toc.h for public API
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

#include "sacd_area_toc.h"

#include <string.h>

#include <libsautil/bswap.h>
#include <libsautil/log.h>
#include <libsautil/mem.h>

#include "sacd_charset.h"

/* Sectors of the fixed part of an area TOC */
enum {
    SECTOR_AREA_DATA = 0,
    SECTOR_TRACK_LIST_1,
    SECTOR_TRACK_LIST_2,
    SECTOR_ISRC_GENRE_1,
    SECTOR_ISRC_GENRE_2,
    FIXED_SECTOR_COUNT
};

/* Part of the TOC that is found through a pointer and that a disc can lack */
typedef struct {
    const uint8_t *data;    /* NULL if absent */
    size_t size;            /* Up to the end of the TOC */
} toc_section_t;

static toc_section_t find_section(const uint8_t *toc, size_t toc_size, uint16_t sector_ptr,
                                  uint64_t signature, size_t min_size, const char *name)
{
    const size_t offset = (size_t)ntoh16(sector_ptr) * SACD_LSN_SIZE;
    toc_section_t section = {NULL, 0};

    if (offset == 0) {
        return section;
    }
    if (offset >= toc_size || toc_size - offset < min_size ||
        memcmp(toc + offset, &signature, sizeof(signature)) != 0) {
        sa_log(NULL, SA_LOG_WARNING, "area TOC: ignoring a damaged %s\n", name);
        return section;
    }

    section.data = toc + offset;
    section.size = toc_size - offset;
    return section;
}

static uint16_t read_u16(const uint8_t *data)
{
    return (uint16_t)(data[0] << 8 | data[1]);
}

static bool is_text_channel_used(const area_toc_t *ctx, uint32_t channel)
{
    return ctx->channel_info[channel].character_set_code != 0 &&
           ctx->channel_info[channel].language_code != 0;
}

static void parse_area_text(area_toc_t *ctx, const area_data_t *area)
{
    uint32_t count = area->text_channels.text_channel_count;

    ctx->text_channel_count = count <= MAX_TEXT_CHANNEL_COUNT ? count : 0;

    for (uint32_t channel = 0; channel < ctx->text_channel_count; channel++) {
        const area_text_channel_t *texts = &area->area_text[channel];
        const uint16_t offsets[MAX_AREA_TEXT_TYPE_COUNT] = {
            [AREA_TEXT_TYPE_NAME] = ntoh16(texts->area_description_ptr),
            [AREA_TEXT_TYPE_COPYRIGHT] = ntoh16(texts->area_copyright_ptr),
            [AREA_TEXT_TYPE_NAME_PHONETIC] = ntoh16(texts->area_description_phonetic_ptr),
            [AREA_TEXT_TYPE_COPYRIGHT_PHONETIC] = ntoh16(texts->area_copyright_phonetic_ptr),
        };

        ctx->channel_info[channel] = area->text_channels.info[channel];
        if (!is_text_channel_used(ctx, channel)) {
            continue;
        }
        for (int type = 0; type < MAX_AREA_TEXT_TYPE_COUNT; type++) {
            if (offsets[type] != 0 && offsets[type] < SACD_LSN_SIZE) {
                ctx->area_info.text[channel][type] = sacd_special_string_to_utf8(
                    (const char *)area + offsets[type], SACD_LSN_SIZE - offsets[type],
                    ctx->channel_info[channel].character_set_code);
            }
        }
    }
}

/* Index 0 is the pause before the track, index 1 its start; the list has only the later ones */
static int parse_indexes(area_toc_track_info_t *track, uint32_t pause_start, uint32_t track_start,
                         const toc_section_t *index_list, uint32_t track_idx)
{
    const uint32_t track_end = track_start + track->track_length;
    const uint8_t *starts = NULL;
    uint32_t count = 0;

    if (index_list->data) {
        const index_list_t *list = (const index_list_t *)index_list->data;
        const size_t offset = ntoh16(list->index_ptr[track_idx]);

        if (offset != 0 && offset < index_list->size) {
            count = index_list->data[offset];
            starts = index_list->data + offset + 1;
            if (count > MAX_INDEX_COUNT - 1) {
                count = MAX_INDEX_COUNT - 1;
            }
            if (count * sizeof(time_sacd_t) > index_list->size - offset - 1) {
                count = 0;
            }
        }
    }

    track->index_start = (uint32_t *)sa_malloc((count + 2) * sizeof(*track->index_start));
    if (!track->index_start) {
        return SACD_AREA_TOC_MEMORY_ALLOCATION_ERROR;
    }
    track->index_start[0] = pause_start;
    track->index_start[1] = track_start;
    track->index_count = 2;

    for (uint32_t i = 0; i < count; i++) {
        time_sacd_t time;
        uint32_t start;

        memcpy(&time, starts + i * sizeof(time), sizeof(time));
        start = time_to_frame(time);
        if (start <= track->index_start[track->index_count - 1] || start >= track_end) {
            break;
        }
        track->index_start[track->index_count++] = start;
    }
    return SACD_AREA_TOC_OK;
}

static int parse_track_text(area_toc_track_info_t *track, uint32_t channel, uint8_t charset,
                            const toc_section_t *text_list, size_t offset)
{
    const size_t item_header_size = offsetof(toc_text_t, text);
    size_t position = offset + offsetof(text_item_t, text);
    area_toc_text_track_t *items;
    uint8_t count;

    if (offset == 0 || position > text_list->size || text_list->data[offset] == 0) {
        return SACD_AREA_TOC_OK;
    }

    count = text_list->data[offset];
    items = (area_toc_text_track_t *)sa_calloc(count, sizeof(*items));
    if (!items) {
        return SACD_AREA_TOC_MEMORY_ALLOCATION_ERROR;
    }
    track->track_text[channel] = items;

    for (uint8_t i = 0; i < count && position + item_header_size < text_list->size; i++) {
        const char *text = (const char *)text_list->data + position + item_header_size;
        const size_t room = text_list->size - position - item_header_size;
        const char *end = (const char *)memchr(text, 0, room);
        const size_t length = end ? (size_t)(end - text) : room;

        items[i].text_type = text_list->data[position];
        items[i].text = sacd_special_string_to_utf8(text, length, charset);
        track->track_text_item_count[channel] = (uint8_t)(i + 1);

        /* Items start at a multiple of four bytes */
        position += (item_header_size + length + 1 + 3) & ~(size_t)3;
    }
    return SACD_AREA_TOC_OK;
}

static int parse_tracks(area_toc_t *ctx, const uint8_t *toc, const toc_section_t *text_list,
                        const toc_section_t *index_list)
{
    const track_list_1_t *lsns =
        (const track_list_1_t *)(toc + SECTOR_TRACK_LIST_1 * SACD_LSN_SIZE);
    const track_list_2_t *times =
        (const track_list_2_t *)(toc + SECTOR_TRACK_LIST_2 * SACD_LSN_SIZE);
    const isrc_genre_list_1_t *codes1 =
        (const isrc_genre_list_1_t *)(toc + SECTOR_ISRC_GENRE_1 * SACD_LSN_SIZE);
    const isrc_genre_list_2_t *codes2 =
        (const isrc_genre_list_2_t *)(toc + SECTOR_ISRC_GENRE_2 * SACD_LSN_SIZE);
    uint32_t pause_start = 0;

    if (ctx->track_count == 0) {
        return SACD_AREA_TOC_OK;
    }
    ctx->track_info =
        (area_toc_track_info_t *)sa_calloc(ctx->track_count, sizeof(*ctx->track_info));
    if (!ctx->track_info) {
        return SACD_AREA_TOC_MEMORY_ALLOCATION_ERROR;
    }

    for (uint32_t i = 0; i < ctx->track_count; i++) {
        area_toc_track_info_t *track = &ctx->track_info[i];
        const uint32_t track_start = time_to_frame(times->info_1[i].track_start_time_code);
        uint32_t last_lsn = ctx->track_area_end;
        int ret;

        track->isrc = i < ISRC_FIRST_SECTOR_COUNT ? codes1->isrc_1[i]
                                                  : codes2->isrc_2[i - ISRC_FIRST_SECTOR_COUNT];
        track->genre.genre_table = codes2->genre[i].genre_table;
        track->genre.index = ntoh16(codes2->genre[i].genre_index);
        track->track_length = time_to_frame(times->info_2[i].track_time_length);
        track->track_mode = times->info_1[i].track_mode;
        track->track_flag_tmf1 = times->info_2[i].track_flag_tmf1 == 1;
        track->track_flag_tmf2 = times->info_2[i].track_flag_tmf2 == 1;
        track->track_flag_tmf3 = times->info_2[i].track_flag_tmf3 == 1;
        track->track_flag_tmf4 = times->info_2[i].track_flag_tmf4 == 1;
        track->track_flag_ilp = times->info_2[i].track_flag_ilp == 1;

        /* A track can end in the sector in which the next one starts */
        track->track_start_lsn = ntoh32(lsns->track_start_lsn[i]);
        if (i + 1 < ctx->track_count) {
            last_lsn = ntoh32(lsns->track_start_lsn[i + 1]);
        }
        if (track->track_start_lsn <= last_lsn) {
            track->track_sector_length = last_lsn - track->track_start_lsn + 1;
        }

        ret = parse_indexes(track, pause_start, track_start, index_list, i);
        if (ret != SACD_AREA_TOC_OK) {
            return ret;
        }
        pause_start = track_start + track->track_length;

        for (uint32_t channel = 0; text_list->data && channel < ctx->text_channel_count;
             channel++) {
            const size_t pointer = offsetof(track_text_header_t, track_text_item_ptr) +
                                   (channel * ctx->track_count + i) * sizeof(uint16_t);

            if (!is_text_channel_used(ctx, channel) ||
                pointer + sizeof(uint16_t) > text_list->size) {
                continue;
            }
            ret = parse_track_text(track, channel, ctx->channel_info[channel].character_set_code,
                                   text_list, read_u16(text_list->data + pointer));
            if (ret != SACD_AREA_TOC_OK) {
                return ret;
            }
        }
    }
    return SACD_AREA_TOC_OK;
}

static int parse_access_list(area_toc_t *ctx, const toc_section_t *section)
{
    const access_list_t *list = (const access_list_t *)section->data;
    uint16_t count;

    if (!list) {
        return SACD_AREA_TOC_OK;
    }
    count = ntoh16(list->entry_count);
    if (count == 0 || count > MAX_ACCESS_LIST_COUNT || list->main_step_size == 0) {
        sa_log(NULL, SA_LOG_WARNING, "area TOC: ignoring a damaged access list\n");
        return SACD_AREA_TOC_OK;
    }

    ctx->frame_info.entries =
        (area_toc_access_entry_t *)sa_malloc(count * sizeof(*ctx->frame_info.entries));
    if (!ctx->frame_info.entries) {
        return SACD_AREA_TOC_MEMORY_ALLOCATION_ERROR;
    }
    ctx->frame_info.num_entries = count;
    ctx->frame_info.step_size = list->main_step_size;

    for (uint32_t i = 0; i < count; i++) {
        const uint8_t *lsn = list->main_acc_list[i].entry;

        ctx->frame_info.entries[i].lsn = (uint32_t)lsn[0] << 16 | (uint32_t)lsn[1] << 8 | lsn[2];
        ctx->frame_info.entries[i].margin = ntoh16(list->main_acc_list[i].access_flags) & 0x7FFF;
    }
    return SACD_AREA_TOC_OK;
}

static int check_area_format(const area_data_t *area, channel_t area_type)
{
    const bool stereo = area->channel_count == 2;

    if (area_type == TWO_CHANNEL ? !stereo
                                 : area->channel_count != 5 && area->channel_count != 6) {
        return SACD_AREA_TOC_CHANNEL_COUNT;
    }

    switch (area->frame_format) {
    case FRAME_FORMAT_DST:
        return SACD_AREA_TOC_OK;
    case FRAME_FORMAT_DSD_3_IN_14:
    case FRAME_FORMAT_DSD_3_IN_16:
        /* The layout of these is only defined for stereo */
        return stereo ? SACD_AREA_TOC_OK : SACD_AREA_TOC_FRAME_FORMAT;
    default:
        return SACD_AREA_TOC_FRAME_FORMAT;
    }
}

static bool has_signature(const uint8_t *toc, uint32_t sector, uint64_t signature)
{
    return memcmp(toc + (size_t)sector * SACD_LSN_SIZE, &signature, sizeof(signature)) == 0;
}

static int parse_area(area_toc_t *ctx, const uint8_t *toc, size_t toc_size, channel_t area_type,
                      sacd_input_t *input)
{
    const area_data_t *area = (const area_data_t *)toc;
    const uint32_t total_sectors = sacd_input_total_sectors(input);
    toc_section_t access_list, text_list, index_list;
    int ret;

    if (!has_signature(toc, SECTOR_AREA_DATA,
                       area_type == TWO_CHANNEL ? AREA_2CH_TOC_SIGN : AREA_MCH_TOC_SIGN) ||
        !has_signature(toc, SECTOR_TRACK_LIST_1, TRACK_LIST1_SIGN) ||
        !has_signature(toc, SECTOR_TRACK_LIST_2, TRACK_LIST2_SIGN) ||
        !has_signature(toc, SECTOR_ISRC_GENRE_1, ISRC_GENRE_SIGN)) {
        return SACD_AREA_TOC_INVALID_SIGNATURE;
    }

    ret = check_area_format(area, area_type);
    if (ret != SACD_AREA_TOC_OK) {
        return ret;
    }

    ctx->version = area->version;
    ctx->max_byte_rate = ntoh32(area->max_byte_rate);
    ctx->fs_code = area->fs_code;
    ctx->frame_format = (frame_format_t)area->frame_format;
    ctx->channel_count = area->channel_count;
    ctx->loudspeaker_config = area->loudspeaker_config;
    ctx->extra_settings = area->extra_settings;
    ctx->max_available_channels = area->max_available_channels;
    ctx->mute_flags = area->area_mute_flags;
    ctx->track_attribute = area->track_attribute;
    ctx->total_area_play_time = time_to_frame(area->total_area_play_time);
    ctx->track_offset = area->track_offset;
    ctx->track_count = area->track_count;
    ctx->track_area_start = ntoh32(area->track_area_start_address);
    ctx->track_area_end = ntoh32(area->track_area_end_address);
    if (ctx->track_area_start > ctx->track_area_end) {
        return SACD_AREA_TOC_NO_DATA;
    }
    if (total_sectors > 0 && ctx->track_area_end >= total_sectors) {
        sa_log(NULL, SA_LOG_WARNING, "area TOC: the audio ends at sector %u of %u\n",
               ctx->track_area_end, total_sectors);
    }

    access_list = find_section(toc, toc_size, area->access_list_ptr, ACCESS_LIST_SIGN,
                               sizeof(access_list_t), "access list");
    text_list = find_section(toc, toc_size, area->track_text_ptr, TRACK_TEXT_SIGN,
                             SACD_LSN_SIZE, "track text");
    index_list = find_section(toc, toc_size, area->index_list_ptr, INDEX_LIST_SIGN,
                              SACD_LSN_SIZE, "index list");

    parse_area_text(ctx, area);
    ret = parse_tracks(ctx, toc, &text_list, &index_list);
    if (ret == SACD_AREA_TOC_OK) {
        ret = parse_access_list(ctx, &access_list);
    }
    if (ret != SACD_AREA_TOC_OK) {
        return ret;
    }

    ctx->frame_reader = sacd_frame_reader_create(ctx, input);
    return ctx->frame_reader ? SACD_AREA_TOC_OK : SACD_AREA_TOC_MEMORY_ALLOCATION_ERROR;
}

int sacd_area_toc_read(area_toc_t **out, uint32_t toc_lsn, uint16_t toc_length,
                       channel_t area_type, sacd_input_t *input)
{
    const size_t toc_size = (size_t)toc_length * SACD_LSN_SIZE;
    area_toc_t *ctx;
    uint8_t *toc;
    uint32_t sectors_read;
    int ret;

    *out = NULL;
    if (toc_length < FIXED_SECTOR_COUNT) {
        return SACD_AREA_TOC_NO_DATA;
    }

    ctx = (area_toc_t *)sa_calloc(1, sizeof(*ctx));
    toc = (uint8_t *)sa_malloc(toc_size);
    if (!ctx || !toc) {
        ret = SACD_AREA_TOC_MEMORY_ALLOCATION_ERROR;
    } else if (sacd_input_read_sectors(input, toc_lsn, toc_length, toc, &sectors_read) !=
               SACD_INPUT_OK) {
        ret = SACD_AREA_TOC_IO_ERROR;
    } else {
        ret = parse_area(ctx, toc, toc_size, area_type, input);
    }
    sa_free(toc);

    if (ret != SACD_AREA_TOC_OK) {
        sacd_area_toc_destroy(ctx);
        return ret;
    }
    *out = ctx;
    return SACD_AREA_TOC_OK;
}

void sacd_area_toc_destroy(area_toc_t *ctx)
{
    if (!ctx) {
        return;
    }

    for (int channel = 0; channel < MAX_TEXT_CHANNEL_COUNT; channel++) {
        for (int type = 0; type < MAX_AREA_TEXT_TYPE_COUNT; type++) {
            sa_free(ctx->area_info.text[channel][type]);
        }
    }

    for (uint32_t i = 0; ctx->track_info && i < ctx->track_count; i++) {
        area_toc_track_info_t *track = &ctx->track_info[i];

        sa_free(track->index_start);
        for (int channel = 0; channel < MAX_TEXT_CHANNEL_COUNT; channel++) {
            for (int item = 0; item < track->track_text_item_count[channel]; item++) {
                sa_free(track->track_text[channel][item].text);
            }
            sa_free(track->track_text[channel]);
        }
    }
    sa_free(ctx->track_info);
    sa_free(ctx->frame_info.entries);
    sacd_frame_reader_destroy(ctx->frame_reader);
    sa_free(ctx);
}

sacd_version_t sacd_area_toc_get_version(area_toc_t *ctx)
{
    return ctx->version;
}

uint8_t sacd_area_toc_get_text_channel_count(area_toc_t *ctx)
{
    return (uint8_t)ctx->text_channel_count;
}

/**
 * @brief Get language code and character set for a specific text channel.
 *
 * @param text_channel_nr Text channel number (1-based, 1 to text_channel_count)
 * @param language_code Output: Pointer to 2-character ISO 639 language code (NOT null-terminated)
 * @param character_set_code Output: Character set code (1=ISO646, 2=ISO8859-1, etc.)
 * @return SACD_AREA_TOC_OK on success, SACD_AREA_TOC_INVALID_ARGUMENT if channel number is out of range.
 */
int sacd_area_toc_get_text_channel_info(area_toc_t *ctx, uint8_t channel_number,
                                      char **out_language_code, uint8_t *out_charset_code)
{
    /* Validate channel number is in valid range (1-based) */
    if ((channel_number > ctx->text_channel_count) || (channel_number < 1))
    {
        return SACD_AREA_TOC_INVALID_ARGUMENT;
    }
    *out_language_code = (char *)&(ctx->channel_info[channel_number - 1].language_code);
    *out_charset_code = ctx->channel_info[channel_number - 1].character_set_code;
    return SACD_AREA_TOC_OK;
}

frame_format_t sacd_area_toc_get_frame_format_enum(area_toc_t *ctx)
{
    return ctx->frame_format;
}

/* ========================================================================
 * Area Properties
 * ======================================================================== */

uint32_t sacd_area_toc_get_total_play_time(area_toc_t *ctx)
{
    return ctx->total_area_play_time;
}

uint32_t sacd_area_toc_get_sample_frequency(area_toc_t* ctx) {
  return ctx->fs_code == 4 ? SACD_SAMPLING_FREQUENCY : 0;
}

uint8_t sacd_area_toc_get_sample_frequency_code(area_toc_t* ctx) {
  return ctx->fs_code;
}

uint8_t sacd_area_toc_get_frame_format(area_toc_t *ctx)
{
    return ctx->frame_format;
}

uint32_t sacd_area_toc_get_max_byte_rate(area_toc_t *ctx)
{
    return ctx->max_byte_rate;
}

void sacd_area_toc_get_loudspeaker_config(area_toc_t *ctx, uint8_t *out_loudspeaker_config,
                                  uint8_t *out_ch4_usage)
{
    *out_loudspeaker_config = ctx->loudspeaker_config;
    *out_ch4_usage = ctx->extra_settings;
}

uint8_t sacd_area_toc_get_mute_flags(area_toc_t *ctx)
{
    return ctx->mute_flags;
}

uint8_t sacd_area_toc_get_max_available_channels(area_toc_t *ctx)
{
    return ctx->max_available_channels;
}

uint8_t sacd_area_toc_get_copy_protection_flags(area_toc_t *ctx)
{
    return ctx->track_attribute;
}

uint16_t sacd_area_toc_get_channel_count(area_toc_t *ctx)
{
    return ctx->channel_count;
}

uint8_t sacd_area_toc_get_track_offset(area_toc_t *ctx)
{
    return ctx->track_offset;
}

/* ========================================================================
 * Track Information
 * ======================================================================== */

uint8_t sacd_area_toc_get_track_count(area_toc_t *ctx)
{
    return ctx->track_count;
}

uint8_t sacd_area_toc_get_track_index_count(area_toc_t *ctx, uint8_t track_num)
{
    if (track_num < 1 || track_num > ctx->track_count || !ctx->track_info) {
        return 0;
    }
    return (uint8_t)(ctx->track_info[track_num - 1].index_count - 1);
}

area_isrc_t sacd_area_toc_get_track_isrc_num(area_toc_t *ctx, uint8_t track_num)
{
    static const area_isrc_t empty_isrc = {0};
    if (track_num < 1 || track_num > ctx->track_count || !ctx->track_info) {
        return empty_isrc;
    }
    return ctx->track_info[track_num - 1].isrc;
}

uint8_t sacd_area_toc_get_track_mode(area_toc_t *ctx, uint8_t track_num)
{
    if (track_num < 1 || track_num > ctx->track_count || !ctx->track_info) {
        return 0;
    }
    return ctx->track_info[track_num - 1].track_mode;
}

bool sacd_area_toc_get_track_flag_mute1(area_toc_t *ctx, uint8_t track_num)
{
    if (track_num < 1 || track_num > ctx->track_count || !ctx->track_info) {
        return false;
    }
    return ctx->track_info[track_num - 1].track_flag_tmf1;
}

bool sacd_area_toc_get_track_flag_mute2(area_toc_t *ctx, uint8_t track_num)
{
    if (track_num < 1 || track_num > ctx->track_count || !ctx->track_info) {
        return false;
    }
    return ctx->track_info[track_num - 1].track_flag_tmf2;
}

bool sacd_area_toc_get_track_flag_mute3(area_toc_t *ctx, uint8_t track_num)
{
    if (track_num < 1 || track_num > ctx->track_count || !ctx->track_info) {
        return false;
    }
    return ctx->track_info[track_num - 1].track_flag_tmf3;
}

bool sacd_area_toc_get_track_flag_mute4(area_toc_t *ctx, uint8_t track_num)
{
    if (track_num < 1 || track_num > ctx->track_count || !ctx->track_info) {
        return false;
    }
    return ctx->track_info[track_num - 1].track_flag_tmf4;
}

bool sacd_area_toc_get_track_flag_ilp(area_toc_t *ctx, uint8_t track_num)
{
    if (track_num < 1 || track_num > ctx->track_count || !ctx->track_info) {
        return false;
    }
    return ctx->track_info[track_num - 1].track_flag_ilp;
}

void sacd_area_toc_get_track_genre(area_toc_t *ctx, uint8_t track_num, uint8_t *out_genre_table,
                           uint16_t *out_genre_index)
{
    if (track_num < 1 || track_num > ctx->track_count || !ctx->track_info) {
        return;
    }
    *out_genre_table = ctx->track_info[track_num - 1].genre.genre_table;
    *out_genre_index = ctx->track_info[track_num - 1].genre.index;
}

void sacd_area_toc_get_track_sectors(area_toc_t *ctx, uint8_t track_num,
                             uint32_t *out_start_sector, uint32_t *out_sector_count)
{
    if (track_num < 1 || track_num > ctx->track_count || !ctx->track_info) {
        return;
    }
    *out_start_sector = ctx->track_info[track_num - 1].track_start_lsn;
    *out_sector_count = ctx->track_info[track_num - 1].track_sector_length;
}

uint32_t sacd_area_toc_get_track_frame_length(area_toc_t *ctx, uint8_t track_num)
{
    if (track_num < 1 || track_num > ctx->track_count || !ctx->track_info) {
        return 0;
    }
    return ctx->track_info[track_num - 1].track_length;
}

uint32_t sacd_area_toc_get_track_pause(area_toc_t *ctx, uint8_t track_num)
{
    const uint32_t pause_start = sacd_area_toc_get_index_start(ctx, track_num, 0);
    const uint32_t track_start = sacd_area_toc_get_index_start(ctx, track_num, 1);

    return track_start > pause_start ? track_start - pause_start : 0;
}

static const area_toc_track_info_t *get_track(const area_toc_t *ctx, uint8_t track_num)
{
    return track_num >= 1 && track_num <= ctx->track_count ? &ctx->track_info[track_num - 1]
                                                           : NULL;
}

uint32_t sacd_area_toc_get_index_start(area_toc_t *ctx, uint8_t track_num, uint8_t index_num)
{
    const area_toc_track_info_t *track = get_track(ctx, track_num);

    return track && index_num < track->index_count ? track->index_start[index_num] : 0;
}

uint32_t sacd_area_toc_get_index_end(area_toc_t *ctx, uint8_t track_num, uint8_t index_num)
{
    const area_toc_track_info_t *track = get_track(ctx, track_num);

    if (!track || index_num >= track->index_count) {
        return 0;
    }
    if (index_num + 1u < track->index_count) {
        return track->index_start[index_num + 1] - 1;
    }
    return track->index_start[1] + track->track_length - 1;
}

/* ========================================================================
 * Text Metadata Operations
 * ======================================================================== */

/**
 * @brief Get area-level text metadata.
 *
 * Retrieves descriptive text for the entire audio area (not track-specific).
 *
 * @param text_channel_nr Text channel (language) number (1-based).
 * @param text_type Type of text to retrieve:
 *                  - AREA_TEXT_TYPE_NAME (0): Area description
 *                  - AREA_TEXT_TYPE_COPYRIGHT (1): Copyright notice
 *                  - AREA_TEXT_TYPE_NAME_PHONETIC (2): Phonetic area name
 *                  - AREA_TEXT_TYPE_COPYRIGHT_PHONETIC (3): Phonetic copyright
 * @return Pointer to UTF-8 text string, or NULL if not available.
 */
char *sacd_area_toc_get_area_text(area_toc_t *ctx, uint8_t channel_number,
                          area_text_type_t text_type)
{
    /* Validate channel_number is within bounds (1-based) */
    if (channel_number < 1 || channel_number > MAX_TEXT_CHANNEL_COUNT) {
        return NULL;
    }
    /* Validate text_type is within bounds */
    if (text_type >= MAX_AREA_TEXT_TYPE_COUNT) {
        return NULL;
    }
    return ctx->area_info.text[channel_number - 1][text_type];
}

/**
 * @brief Get track-specific text metadata.
 *
 * Retrieves text metadata for a specific track (title, performer, composer, etc.).
 * Searches through the track's text items to find the requested type.
 *
 * @param track_num Track number (1-based).
 * @param text_channel_nr Text channel (language) number (1-based).
 * @param text_item Type of text to retrieve (track_type_t):
 *                  - TRACK_TYPE_TITLE (0x01): Track title
 *                  - TRACK_TYPE_PERFORMER (0x02): Performer/artist
 *                  - TRACK_TYPE_SONGWRITER (0x03): Songwriter
 *                  - TRACK_TYPE_COMPOSER (0x04): Composer
 *                  - TRACK_TYPE_ARRANGER (0x05): Arranger
 *                  - TRACK_TYPE_MESSAGE (0x06): Message
 *                  - TRACK_TYPE_EXTRA_MESSAGE (0x07): Extra message
 *                  - 0x81-0x87: Phonetic versions of the above
 * @param p_available Output: Set to false if text item not available for this track.
 * @return Pointer to UTF-8 text string, or NULL if not available.
 */
char *sacd_area_toc_get_track_text(area_toc_t *ctx, uint8_t track_num, uint8_t channel_number,
                                   track_type_t text_item)
{
    const area_toc_track_info_t *track = get_track(ctx, track_num);

    if (!track || channel_number < 1 || channel_number > MAX_TEXT_CHANNEL_COUNT) {
        return NULL;
    }
    for (int i = 0; i < track->track_text_item_count[channel_number - 1]; i++) {
        if (track->track_text[channel_number - 1][i].text_type == text_item) {
            return track->track_text[channel_number - 1][i].text;
        }
    }
    return NULL;
}

bool sacd_area_toc_get_access_list_range(const area_toc_t *ctx, uint32_t frame,
                                         uint32_t *first_lsn, uint32_t *last_lsn)
{
    const area_toc_frame_info_t *list = &ctx->frame_info;
    const area_toc_access_entry_t *entry;
    uint32_t index, frames, frame_offset;
    uint64_t estimate;

    if (list->num_entries == 0) {
        return false;
    }

    index = frame / list->step_size;
    if (index >= list->num_entries) {
        index = list->num_entries - 1u;
    }
    entry = &list->entries[index];
    frame_offset = frame - index * list->step_size;

    if (index + 1u < list->num_entries) {
        *last_lsn = entry[1].lsn;
        frames = list->step_size;
    } else {
        *last_lsn = ctx->track_area_end;
        frames = ctx->total_area_play_time > index * list->step_size
                     ? ctx->total_area_play_time - index * list->step_size
                     : 0;
    }
    if (entry->lsn < ctx->track_area_start || *last_lsn > ctx->track_area_end ||
        entry->lsn > *last_lsn || frame_offset > frames) {
        return false;
    }

    /* Within the margin of the entry, the size of the audio grows evenly */
    estimate = frames > 0 ? (uint64_t)(*last_lsn - entry->lsn) * frame_offset / frames : 0;
    *first_lsn = entry->lsn;
    if (estimate > entry->margin) {
        *first_lsn += (uint32_t)estimate - entry->margin;
    }
    return true;
}

/* ========================================================================
 * Format String Helpers
 * ======================================================================== */

const char *sacd_area_toc_get_speaker_config_string(area_toc_t *ctx)
{
    if (ctx->channel_count == 2 && ctx->loudspeaker_config == 0) {
        return "2.0 Stereo";
    }
    if (ctx->channel_count == 5 && ctx->loudspeaker_config == 3) {
        return "5.0 Surround";
    }
    if (ctx->channel_count == 6 && ctx->loudspeaker_config == 4) {
        return "5.1 Surround";
    }
    return "Unknown";
}

const char *sacd_area_toc_get_frame_format_string(area_toc_t *ctx)
{
    switch (ctx->frame_format) {
    case FRAME_FORMAT_DST:
        return "DST";
    case FRAME_FORMAT_DSD_3_IN_14:
        return "DSD (3-in-14)";
    case FRAME_FORMAT_DSD_3_IN_16:
        return "DSD (3-in-16)";
    default:
        return "Unknown";
    }
}
