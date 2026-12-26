/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Super Audio CD Master Table of Contents (Master TOC) parser and accessor functions.
 * This module provides functionality to read, parse, and access the Master TOC of a Super Audio CD.
 * The Master TOC contains disc-level and album-level metadata including:
 * - Album and disc catalog numbers
 * - Genre information
 * - Manufacturing information
 * - Pointers to Area TOCs (2-Channel Stereo and Multi Channel)
 * - Disc creation date and web link information
 * The Master TOC is stored in three redundant copies on the disc at sectors 510, 520, and 530,
 * occupying 10 sectors each (sectors 0-9 of each copy).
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

#ifndef LIBSACD_SACD_MASTER_TOC_H
#define LIBSACD_SACD_MASTER_TOC_H

#include <libsautil/bswap.h>

#include "sacd_input.h"
#include "sacd_specification.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    SACD_MASTER_TOC_OK = 0,
    SACD_MASTER_TOC_IO_ERROR,
    SACD_MASTER_TOC_MEMORY_ALLOCATION_ERROR,
    SACD_MASTER_TOC_INVALID_SIGNATURE,
    SACD_MASTER_TOC_INVALID_ARGUMENT
} master_toc_state_t;

/**
 * @brief Genre information consisting of a table identifier and an index within that table.
 */
typedef struct {
    /**
     * @brief Identifies the specific genre table.
     * - 0: Not used
     * - 1: General genre Table
     * - 2: Japanese genre Table
     * - 3..255: Reserved
     */
    uint8_t genre_table;

    /**
     * @brief The index within the selected genre_table.
     */
    uint16_t index;
} master_toc_genre_t;

/**
 * @brief Contains metadata for either disc or album information.
 *
 * This structure holds catalog number, text strings in multiple languages/character sets,
 * and genre information. It is used for both disc-level and album-level metadata.
 */
typedef struct {
    /**
     * @brief Catalog number (e.g., UPC/EAN), null-terminated.
     */
    char catalog_num[MAX_CATALOG_LENGTH + 1];

    /**
     * @brief Text strings organized by text channel and text type.
     * - First dimension: Text channel (0 to MAX_TEXT_CHANNEL_COUNT-1)
     * - Second dimension: Text type (title, artist, publisher, copyright, and phonetic variants)
     * Each string is allocated UTF-8, or NULL if the disc does not have it.
     */
    char* text[MAX_TEXT_CHANNEL_COUNT][MAX_TEXT_TYPE_COUNT];

    /**
     * @brief Genre codes (up to 4 genres can be specified).
     */
    master_toc_genre_t genre[MAX_GENRE_COUNT];
} master_toc_info_t;

/**
 * @brief Master TOC context structure containing all disc and album metadata.
 *
 * This structure is populated by reading the Master TOC sectors from the SACD disc.
 * It contains parsed information from master_toc_0_t, master_text_t, and manuf_info_t structures.
 */
typedef struct {
    /**
     * @brief SACD specification version (major.minor).
     */
    sacd_version_t version;

    /**
     * @brief Number of text channels available (0 to 8).
     * Each text channel can have a different language and character set.
     */
    uint32_t text_channel_count;

    /**
     * @brief Language and character set information for each text channel.
     */
    chan_info_t channel_info[MAX_TEXT_CHANNEL_COUNT];

    /**
     * @brief Disc-specific metadata (catalog number, genres, text).
     */
    master_toc_info_t disc_info;

    /**
     * @brief Album-specific metadata (catalog number, genres, text).
     */
    master_toc_info_t album_info;

    /**
     * @brief Logical Sector Number (LSN) of the first Multi Channel Area TOC-1.
     * Set to 0 if Multi Channel area is not present.
     */
    uint32_t mc_toc_area1_start;

    /**
     * @brief LSN of the second Multi Channel Area TOC-2.
     * Set to 0 if Multi Channel area is not present.
     */
    uint32_t mc_toc_area2_start;

    /**
     * @brief Length in sectors of the Multi Channel Area TOC.
     * Set to 0 if Multi Channel area is not present.
     */
    uint16_t mc_toc_area_length;

    /**
     * @brief LSN of the first 2-Channel Stereo Area TOC-1.
     * Set to 544 if present, 0 if not present.
     */
    uint32_t st_toc_area1_start;

    /**
     * @brief LSN of the second 2-Channel Stereo Area TOC-2.
     * Set to 0 if 2-Channel area is not present.
     */
    uint32_t st_toc_area2_start;

    /**
     * @brief Length in sectors of the 2-Channel Stereo Area TOC.
     * Set to 0 if 2-Channel area is not present.
     */
    uint16_t st_toc_area_length;

    /**
     * @brief Manufacturer-specific information string, null-terminated.
     * Format is determined by the disc manufacturer.
     */
    char manufacturer_info[MAX_MANUFACTURER_INFO + 1];

    /**
     * @brief Indicates whether this is a hybrid disc.
     * - true: Hybrid disc (contains both SACD and CD layers)
     * - false: Non-hybrid disc (SACD only)
     */
    bool disc_type_hybrid;

    /**
     * @brief Total number of discs in the album set.
     * Minimum value is 1.
     */
    uint16_t album_size;

    /**
     * @brief Sequence number of this disc within the album.
     * Numbering starts with 1 for the first disc.
     */
    uint16_t album_sequence;

    /**
     * @brief Disc creation date (year, month, day).
     * All fields are 0 if date is not available.
     */
    date_sacd_t date;
} master_toc_t;

/* Lifecycle Management */

/**
 * @brief Read and parse one copy of the master TOC
 *
 * @param[out] out      The master TOC, or NULL on failure. Free with sacd_master_toc_destroy().
 * @param[in]  toc_lsn  MASTER_TOC1_START, MASTER_TOC2_START or MASTER_TOC3_START
 * @return SACD_MASTER_TOC_OK or a master_toc_state_t
 */
int sacd_master_toc_read(master_toc_t **out, uint32_t toc_lsn, sacd_input_t *input);

/** @brief Free a master TOC. NULL is allowed. */
void sacd_master_toc_destroy(master_toc_t *ctx);

/* Area TOC Access */

/* General Information Accessors */

/**
 * @brief Gets the SACD specification version.
 *
 * @param ctx Pointer to the master_toc_t context.
 * @return SACD specification version (major.minor). For this specification, should be 2.0.
 */
sacd_version_t sacd_master_toc_get_sacd_version(master_toc_t *ctx);

/**
 * @brief Gets the number of text channels available.
 *
 * @param ctx Pointer to the master_toc_t context.
 * @return Number of text channels (0 to 8). Each channel can have a different language/character set.
 */
uint8_t sacd_master_toc_get_text_channel_count(master_toc_t *ctx);

/**
 * @brief Gets the language code and character set for a specific text channel.
 *
 * @param ctx Pointer to the master_toc_t context.
 * @param channel_number Text channel number (1-based, range: 1 to text_channel_count).
 * @param out_language_code Output: Pointer to 2-character ISO 639 language code (not null-terminated).
 * @param out_charset_code Output: Character set code (1=ISO646, 2=ISO8859-1, 3=RIS506, etc.).
 * @return SACD_MASTER_TOC_OK on success, SACD_MASTER_TOC_INVALID_ARGUMENT if channel_number is out of range.
 */
int sacd_master_toc_get_text_channel_info(master_toc_t *ctx, uint8_t channel_number,
                                      char **out_language_code, uint8_t *out_charset_code);

/**
 * @brief Checks if the disc is a hybrid disc.
 *
 * @param ctx Pointer to the master_toc_t context.
 * @return true if the disc contains both SACD and CD layers, false otherwise.
 */
bool sacd_master_toc_is_disc_hybrid(master_toc_t* ctx);

/**
 * @brief Gets the manufacturer information string.
 *
 * @param ctx Pointer to the master_toc_t context.
 * @return Pointer to null-terminated manufacturer information string. Format is manufacturer-defined.
 */
char* sacd_master_toc_get_manufacturer_info(master_toc_t* ctx);

/* Album Information Accessors */

/**
 * @brief Gets the total number of discs in the album set.
 *
 * @param ctx Pointer to the master_toc_t context.
 * @return Total number of discs in the album (minimum value is 1).
 */
uint16_t sacd_master_toc_get_album_size(master_toc_t* ctx);

/**
 * @brief Gets the sequence number of this disc within the album.
 *
 * @param ctx Pointer to the master_toc_t context.
 * @return Disc sequence number (1 for the first disc, up to album_size).
 */
uint16_t sacd_master_toc_get_disc_sequence_num(master_toc_t* ctx);

/**
 * @brief Gets the album catalog number.
 *
 * @param ctx Pointer to the master_toc_t context.
 * @return Pointer to null-terminated album catalog number (e.g., UPC/EAN).
 *         All discs in the album have the same catalog number.
 */
char* sacd_master_toc_get_album_catalog_num(master_toc_t* ctx);

/**
 * @brief Gets genre information for the album.
 *
 * @param ctx Pointer to the master_toc_t context.
 * @param genre_number Genre number (1-based, range: 1 to 4).
 * @param out_genre_table Output: Genre table identifier (0=Not used, 1=General, 2=Japanese).
 * @param out_genre_index Output: Index within the specified genre table.
 */
void sacd_master_toc_get_album_genre(master_toc_t* ctx, uint16_t genre_number,
                             uint8_t* out_genre_table, uint16_t* out_genre_index);

/**
 * @brief Gets album text for a specific text channel and text type.
 *
 * @param ctx Pointer to the master_toc_t context.
 * @param channel_number Text channel number (1-based, range: 1 to text_channel_count).
 * @param text_type Type of text to retrieve (ALBUM_TEXT_TYPE_TITLE, ALBUM_TEXT_TYPE_ARTIST, etc.).
 * @return Pointer to UTF-8 string, or NULL if not available.
 */
char* sacd_master_toc_get_album_text(master_toc_t* ctx, uint8_t channel_number,
                             album_text_type_t text_type);

/* Disc Information Accessors */

/**
 * @brief Gets the disc catalog number.
 *
 * @param ctx Pointer to the master_toc_t context.
 * @return Pointer to null-terminated disc catalog number.
 *         This uniquely identifies the specific disc within the album.
 */
char* sacd_master_toc_get_disc_catalog_num(master_toc_t* ctx);

/**
 * @brief Gets genre information for the disc.
 *
 * @param ctx Pointer to the master_toc_t context.
 * @param genre_number Genre number (1-based, range: 1 to 4).
 * @param out_genre_table Output: Genre table identifier (0=Not used, 1=General, 2=Japanese).
 * @param out_genre_index Output: Index within the specified genre table.
 */
void sacd_master_toc_get_disc_genre(master_toc_t* ctx, uint16_t genre_number,
                            uint8_t* out_genre_table, uint16_t* out_genre_index);

/**
 * @brief Gets the disc creation date.
 *
 * @param ctx Pointer to the master_toc_t context.
 * @param out_year Output: Year (0 if not available).
 * @param out_month Output: Month (1-12, 0 if not available).
 * @param out_day Output: Day (1-31, 0 if not available).
 */
void sacd_master_toc_get_disc_date(master_toc_t* ctx, uint16_t* out_year, uint8_t* out_month,
                           uint8_t* out_day);

/**
 * @brief Gets disc text for a specific text channel and text type.
 *
 * @param ctx Pointer to the master_toc_t context.
 * @param channel_number Text channel number (1-based, range: 1 to text_channel_count).
 * @param text_type Type of text to retrieve (ALBUM_TEXT_TYPE_TITLE, ALBUM_TEXT_TYPE_ARTIST, etc.).
 * @return Pointer to UTF-8 string, or NULL if not available.
 */
char* sacd_master_toc_get_disc_text(master_toc_t* ctx, uint8_t channel_number,
                            album_text_type_t text_type);

#ifdef __cplusplus
}
#endif

#endif /* LIBSACD_SACD_MASTER_TOC_H */