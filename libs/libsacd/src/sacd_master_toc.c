/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Implementation of Super Audio CD Master Table of Contents (Master TOC) parser.
 * This file implements the Master TOC parsing and accessor functions. The Master TOC contains
 * disc-level and album-level metadata for SACD discs, stored in three redundant copies on the disc.
 * Master TOC Structure (10 sectors per copy):
 * - Sector 0: master_toc_0_t - General metadata (album info, disc info, text channels, weblink)
 * - Sectors 1-8: master_text_t[0-7] - Text strings for up to 8 text channels
 * - Sector 9: manuf_info_t - Manufacturer-specific information
 * The Master TOC copies are located at:
 * - Copy 1: Sectors 510-519 (MASTER_TOC1_START)
 * - Copy 2: Sectors 520-529 (MASTER_TOC2_START)
 * - Copy 3: Sectors 530-539 (MASTER_TOC3_START)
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

#include "sacd_master_toc.h"

#include <string.h>

#include <libsautil/bswap.h>
#include <libsautil/log.h>
#include <libsautil/mem.h>

#include "sacd_charset.h"

/* Sectors of a master TOC */
enum {
    SECTOR_MASTER_DATA = 0,
    SECTOR_TEXT = 1,        /* One for each text channel */
    SECTOR_MANUFACTURER = SECTOR_TEXT + MAX_TEXT_CHANNEL_COUNT,
    SECTOR_COUNT
};

/* Texts of fixed size are only terminated on the disc if they are shorter */
static void copy_fixed_text(char *text, const char *field, size_t field_size)
{
    memcpy(text, field, field_size);
    text[field_size] = '\0';
}

static void parse_texts(char **texts, const uint16_t *pointers, const uint8_t *sector,
                        uint8_t charset)
{
    for (int type = 0; type < MAX_TEXT_TYPE_COUNT; type++) {
        const uint16_t offset = ntoh16(pointers[type]);

        if (offset != 0 && offset < SACD_LSN_SIZE) {
            texts[type] = sacd_special_string_to_utf8((const char *)sector + offset,
                                                      SACD_LSN_SIZE - offset, charset);
        }
    }
}

static void parse_text_channel(master_toc_t *ctx, uint32_t channel, const uint8_t *sector)
{
    const uint8_t charset = ctx->channel_info[channel].character_set_code;
    const uint64_t signature = MASTER_TEXT_SIGN;
    uint16_t pointers[2 * MAX_TEXT_TYPE_COUNT];

    if (charset == 0 || ctx->channel_info[channel].language_code == 0) {
        return;
    }
    if (memcmp(sector, &signature, sizeof(signature)) != 0) {
        sa_log(NULL, SA_LOG_WARNING, "master TOC: ignoring a damaged text channel\n");
        return;
    }

    /* The pointers are in the order of album_text_type_t, first of the album, then of the disc */
    memcpy(pointers, sector + offsetof(master_text_t, album_title_ptr), sizeof(pointers));
    parse_texts(ctx->album_info.text[channel], pointers, sector, charset);
    parse_texts(ctx->disc_info.text[channel], pointers + MAX_TEXT_TYPE_COUNT, sector, charset);
}

static int parse_master_toc(master_toc_t *ctx, const uint8_t *toc)
{
    const master_toc_0_t *master = (const master_toc_0_t *)toc;
    const manuf_info_t *manufacturer =
        (const manuf_info_t *)(toc + SECTOR_MANUFACTURER * SACD_LSN_SIZE);
    uint32_t channel_count = master->text_channels.text_channel_count;

    if (master->signature != MASTER_TOC_SIGN) {
        return SACD_MASTER_TOC_INVALID_SIGNATURE;
    }

    ctx->version = master->version;
    ctx->disc_type_hybrid = master->disc.disc_type_hybrid == 1;
    ctx->album_size = ntoh16(master->album.album_set_size);
    ctx->album_sequence = ntoh16(master->album.album_sequence_number);
    ctx->st_toc_area1_start = ntoh32(master->disc.stereo_toc_1_lsn);
    ctx->st_toc_area2_start = ntoh32(master->disc.stereo_toc_2_lsn);
    ctx->st_toc_area_length = ntoh16(master->disc.stereo_toc_length);
    ctx->mc_toc_area1_start = ntoh32(master->disc.mc_toc_1_lsn);
    ctx->mc_toc_area2_start = ntoh32(master->disc.mc_toc_2_lsn);
    ctx->mc_toc_area_length = ntoh16(master->disc.mc_toc_length);
    ctx->date.year = ntoh16(master->disc.disc_date.year);
    ctx->date.month = master->disc.disc_date.month;
    ctx->date.day = master->disc.disc_date.day;

    copy_fixed_text(ctx->disc_info.catalog_num, master->disc.disc_catalog_number,
                    MAX_CATALOG_LENGTH);
    copy_fixed_text(ctx->album_info.catalog_num, master->album.album_catalog_number,
                    MAX_CATALOG_LENGTH);
    if (manufacturer->signature == MANUF_INFO_SIGN) {
        copy_fixed_text(ctx->manufacturer_info, manufacturer->info, MAX_MANUFACTURER_INFO);
    }

    for (int i = 0; i < MAX_GENRE_COUNT; i++) {
        ctx->album_info.genre[i].genre_table = master->album.album_genre[i].genre_table;
        ctx->album_info.genre[i].index = ntoh16(master->album.album_genre[i].genre_index);
        ctx->disc_info.genre[i].genre_table = master->disc.disc_genre[i].genre_table;
        ctx->disc_info.genre[i].index = ntoh16(master->disc.disc_genre[i].genre_index);
    }

    ctx->text_channel_count = channel_count <= MAX_TEXT_CHANNEL_COUNT ? channel_count : 0;
    for (uint32_t i = 0; i < ctx->text_channel_count; i++) {
        ctx->channel_info[i] = master->text_channels.info[i];
        parse_text_channel(ctx, i, toc + (SECTOR_TEXT + i) * SACD_LSN_SIZE);
    }
    return SACD_MASTER_TOC_OK;
}

int sacd_master_toc_read(master_toc_t **out, uint32_t toc_lsn, sacd_input_t *input)
{
    master_toc_t *ctx = (master_toc_t *)sa_calloc(1, sizeof(*ctx));
    uint8_t *toc = (uint8_t *)sa_malloc(SECTOR_COUNT * SACD_LSN_SIZE);
    uint32_t sectors_read;
    int ret;

    *out = NULL;
    if (!ctx || !toc) {
        ret = SACD_MASTER_TOC_MEMORY_ALLOCATION_ERROR;
    } else if (sacd_input_read_sectors(input, toc_lsn, SECTOR_COUNT, toc, &sectors_read) !=
               SACD_INPUT_OK) {
        ret = SACD_MASTER_TOC_IO_ERROR;
    } else {
        ret = parse_master_toc(ctx, toc);
    }
    sa_free(toc);

    if (ret != SACD_MASTER_TOC_OK) {
        sacd_master_toc_destroy(ctx);
        return ret;
    }
    *out = ctx;
    return SACD_MASTER_TOC_OK;
}

void sacd_master_toc_destroy(master_toc_t *ctx)
{
    if (!ctx) {
        return;
    }
    for (int channel = 0; channel < MAX_TEXT_CHANNEL_COUNT; channel++) {
        for (int type = 0; type < MAX_TEXT_TYPE_COUNT; type++) {
            sa_free(ctx->album_info.text[channel][type]);
            sa_free(ctx->disc_info.text[channel][type]);
        }
    }
    sa_free(ctx);
}

sacd_version_t sacd_master_toc_get_sacd_version(master_toc_t *ctx)
{
    return ctx->version;
}

uint8_t sacd_master_toc_get_text_channel_count(master_toc_t *ctx)
{
    return (uint8_t)ctx->text_channel_count;
}

/**
 * @brief Gets the language code and character set for a specific text channel.
 *
 * Note: The language code is a 2-character ISO 639 code stored in a uint16_t,
 * and is NOT null-terminated.
 */
int sacd_master_toc_get_text_channel_info(master_toc_t *ctx, uint8_t channel_number,
                                      char **out_language_code, uint8_t *out_charset_code)
{
    /* Validate parameters */
    /* Validate channel_number is in valid range (1-based) */
    if ((channel_number > ctx->text_channel_count) || (channel_number < 1))
    {
        return SACD_MASTER_TOC_INVALID_ARGUMENT;
    }
    *out_language_code = (char *)&(ctx->channel_info[channel_number - 1].language_code);
    *out_charset_code = ctx->channel_info[channel_number - 1].character_set_code;
    return SACD_MASTER_TOC_OK;
}

/* Album Information Accessor Functions */

uint16_t sacd_master_toc_get_album_size(master_toc_t *ctx)
{
    return ctx->album_size;
}

uint16_t sacd_master_toc_get_disc_sequence_num(master_toc_t *ctx)
{
    return ctx->album_sequence;
}

char *sacd_master_toc_get_album_catalog_num(master_toc_t *ctx)
{
    return ctx->album_info.catalog_num;
}

void sacd_master_toc_get_album_genre(master_toc_t *ctx, uint16_t genre_number,
                             uint8_t *out_genre_table, uint16_t *out_genre_index)
{
    /* Validate genre_number is in valid range (1-based, 1 to 4) */
    if (genre_number < 1 || genre_number > MAX_GENRE_COUNT) {
        *out_genre_table = 0;
        *out_genre_index = 0;
        return;
    }
    *out_genre_table = ctx->album_info.genre[genre_number - 1].genre_table;
    *out_genre_index = ctx->album_info.genre[genre_number - 1].index;
}

char *sacd_master_toc_get_album_text(master_toc_t *ctx, uint8_t channel_number,
                             album_text_type_t text_type)
{
    /* Validate channel_number is in valid range (1-based) */
    if (channel_number < 1 || channel_number > MAX_TEXT_CHANNEL_COUNT) {
        return NULL;
    }
    /* Validate text_type is in valid range */
    if (text_type >= MAX_TEXT_TYPE_COUNT) {
        return NULL;
    }
    return ctx->album_info.text[channel_number - 1][text_type];
}

/* Disc Information Accessor Functions */

bool sacd_master_toc_is_disc_hybrid(master_toc_t *ctx)
{
    return ctx->disc_type_hybrid;
}

char *sacd_master_toc_get_manufacturer_info(master_toc_t *ctx)
{
    return ctx->manufacturer_info;
}

char *sacd_master_toc_get_disc_catalog_num(master_toc_t *ctx)
{
    return ctx->disc_info.catalog_num;
}

void sacd_master_toc_get_disc_genre(master_toc_t *ctx, uint16_t genre_number,
                            uint8_t *out_genre_table, uint16_t *out_genre_index)
{
    /* Validate genre_number is in valid range (1-based, 1 to 4) */
    if (genre_number < 1 || genre_number > MAX_GENRE_COUNT) {
        *out_genre_table = 0;
        *out_genre_index = 0;
        return;
    }
    *out_genre_table = ctx->disc_info.genre[genre_number - 1].genre_table;
    *out_genre_index = ctx->disc_info.genre[genre_number - 1].index;
}

void sacd_master_toc_get_disc_date(master_toc_t *ctx, uint16_t *out_year, uint8_t *out_month, uint8_t *out_day)
{
    *out_year = ctx->date.year;
    *out_month = ctx->date.month;
    *out_day = ctx->date.day;
}

char *sacd_master_toc_get_disc_text(master_toc_t *ctx, uint8_t channel_number,
                            album_text_type_t text_type)
{
    /* Validate channel_number is in valid range (1-based) */
    if (channel_number < 1 || channel_number > MAX_TEXT_CHANNEL_COUNT) {
        return NULL;
    }
    /* Validate text_type is in valid range */
    if (text_type >= MAX_TEXT_TYPE_COUNT) {
        return NULL;
    }
    return ctx->disc_info.text[channel_number - 1][text_type];
}
