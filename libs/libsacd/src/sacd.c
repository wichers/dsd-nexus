/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Implementation of the high-level SACD disc reader interface.
 * This file implements the unified SACD reader API that combines Master TOC and
 * Area TOC functionality. It provides lifecycle management, channel selection,
 * metadata access, and audio data retrieval for SACD disc images.
 * The implementation handles:
 * - Context lifecycle (creation, initialization, cleanup, destruction)
 * - Master TOC and Area TOC management
 * - Automatic routing between 2-channel and multi-channel areas
 * - All metadata queries (disc, area, track information)
 * - Audio data extraction (main audio and supplementary data)
 * @see sacd.h for the public API documentation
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

#include <libsacd/sacd.h>

#include "sacd_area_toc.h"
#include "sacd_master_toc.h"

#include "sacd_frame_reader.h"
#include "sacd_input.h"
#include "sacd_internal.h"
#include "sacd_specification.h"

#include <libsautil/log.h>
#include <libsautil/macros.h>
#include <libsautil/mem.h>

#include <inttypes.h>
#include <string.h>

struct sacd_s {
    bool initialized;
    sacd_input_t *input;
    master_toc_t *master_toc;
    area_toc_t *st_area_toc;            /* NULL without a (readable) stereo area */
    area_toc_t *mc_area_toc;            /* NULL without a (readable) multi-channel area */
    channel_t current_channel_type;
    uint32_t current_frame[2];          /* Of each channel_t */
};

area_toc_t *sacd_get_selected_area_toc(sacd_t *ctx)
{
    return ctx->current_channel_type == MULTI_CHANNEL ? ctx->mc_area_toc : ctx->st_area_toc;
}

static int from_master_toc_error(int error)
{
    switch (error) {
    case SACD_MASTER_TOC_OK:
        return SACD_OK;
    case SACD_MASTER_TOC_IO_ERROR:
        return SACD_IO_ERROR;
    case SACD_MASTER_TOC_MEMORY_ALLOCATION_ERROR:
        return SACD_MEMORY_ALLOCATION_ERROR;
    case SACD_MASTER_TOC_INVALID_ARGUMENT:
        return SACD_INVALID_ARGUMENT;
    default:
        return SACD_INVALID_FORMAT;
    }
}

static int from_area_toc_error(int error)
{
    switch (error) {
    case SACD_AREA_TOC_OK:
        return SACD_OK;
    case SACD_AREA_TOC_IO_ERROR:
        return SACD_IO_ERROR;
    case SACD_AREA_TOC_MEMORY_ALLOCATION_ERROR:
        return SACD_MEMORY_ALLOCATION_ERROR;
    case SACD_AREA_TOC_INVALID_ARGUMENT:
        return SACD_INVALID_ARGUMENT;
    default:
        return SACD_INVALID_FORMAT;
    }
}

sacd_t *sacd_create(void)
{
    return (sacd_t *)sa_calloc(1, sizeof(sacd_t));
}

void sacd_destroy(sacd_t *ctx)
{
    if (ctx) {
        sacd_close(ctx);
        sa_free(ctx);
    }
}

/* The disc holds three copies; the requested one is tried first. */
static int read_master_toc(sacd_t *ctx, unsigned int copy_nr)
{
    static const uint32_t copies[] = { MASTER_TOC1_START, MASTER_TOC2_START, MASTER_TOC3_START };
    const unsigned int count = sizeof(copies) / sizeof(copies[0]);
    const unsigned int first = (copy_nr >= 1 && copy_nr <= count) ? copy_nr - 1 : 0;
    int first_error = SACD_OK;

    for (unsigned int i = 0; i < count; i++) {
        const uint32_t lsn = copies[(first + i) % count];
        const int res = from_master_toc_error(
            sacd_master_toc_read(&ctx->master_toc, lsn, ctx->input));

        if (res == SACD_OK || res == SACD_MEMORY_ALLOCATION_ERROR) {
            return res;
        }
        sa_log(NULL, SA_LOG_DEBUG, "sacd: no usable master TOC at sector %" PRIu32 "\n", lsn);
        if (first_error == SACD_OK) {
            first_error = res;
        }
    }
    return first_error;
}

uint32_t sacd_find_area_toc(const sacd_t *ctx, channel_t area_type, unsigned int copy_nr,
                            uint32_t *first_sector)
{
    const master_toc_t *toc = ctx->master_toc;

    if (area_type == MULTI_CHANNEL) {
        *first_sector = copy_nr == 0 ? toc->mc_toc_area1_start : toc->mc_toc_area2_start;
        return *first_sector != 0 ? toc->mc_toc_area_length : 0;
    }
    *first_sector = copy_nr == 0 ? toc->st_toc_area1_start : toc->st_toc_area2_start;
    return *first_sector != 0 ? toc->st_toc_area_length : 0;
}

static bool is_past_the_end(const sacd_t *ctx, uint32_t lsn, uint32_t count)
{
    const uint32_t total_sectors = sacd_input_total_sectors(ctx->input);

    return total_sectors > 0 && (uint64_t)lsn + count > total_sectors;
}

/*
 * Leaves *out NULL and returns SACD_OK when the disc does not have the area. An I/O error means
 * that a copy is there but could not be read, so the area may well be fine.
 */
static int read_area_toc(sacd_t *ctx, channel_t area_type, unsigned int copy_nr, area_toc_t **out)
{
    const bool mc = area_type == MULTI_CHANNEL;
    int first_error = SACD_OK;

    for (unsigned int i = 0; i < 2; i++) {
        uint32_t lsn;
        const uint32_t length = sacd_find_area_toc(ctx, area_type, (copy_nr == 2 ? 1 : 0) ^ i,
                                                   &lsn);
        int res;

        if (lsn == 0) {
            continue;
        }
        res = from_area_toc_error(sacd_area_toc_read(out, lsn, (uint16_t)length, area_type,
                                                     ctx->input));
        if (res == SACD_OK || res == SACD_MEMORY_ALLOCATION_ERROR) {
            return res;
        }
        if (res == SACD_IO_ERROR && is_past_the_end(ctx, lsn, length)) {
            res = SACD_INVALID_FORMAT;
        }
        sa_log(NULL, SA_LOG_WARNING, "sacd: the %s area TOC at sector %" PRIu32 " %s\n",
               mc ? "multi-channel" : "stereo", lsn,
               res == SACD_IO_ERROR ? "cannot be read" : "is damaged");
        if (first_error == SACD_OK || res == SACD_IO_ERROR) {
            first_error = res;
        }
    }
    return first_error;
}

/* Reads the contents of the disc in ctx->input */
static int open_disc(sacd_t *ctx, unsigned int master_toc_nr, unsigned int area_toc_nr)
{
    int res, st_res, mc_res;

    res = sacd_input_authenticate(ctx->input);
    if (res != SACD_INPUT_OK && res != SACD_INPUT_ERR_NOT_SUPPORTED) {
        return SACD_IO_ERROR;
    }

    res = read_master_toc(ctx, master_toc_nr);
    if (res != SACD_OK) {
        return res;
    }

    /*
     * A disc with one damaged area is still useful. After an I/O error the caller has to know:
     * it would take the disc for one without that area.
     */
    st_res = read_area_toc(ctx, TWO_CHANNEL, area_toc_nr, &ctx->st_area_toc);
    mc_res = read_area_toc(ctx, MULTI_CHANNEL, area_toc_nr, &ctx->mc_area_toc);
    if (st_res == SACD_MEMORY_ALLOCATION_ERROR || mc_res == SACD_MEMORY_ALLOCATION_ERROR) {
        return SACD_MEMORY_ALLOCATION_ERROR;
    }
    if (st_res == SACD_IO_ERROR || mc_res == SACD_IO_ERROR) {
        return SACD_IO_ERROR;
    }
    if (!ctx->st_area_toc && !ctx->mc_area_toc) {
        if (st_res != SACD_OK) {
            return st_res;
        }
        return mc_res != SACD_OK ? mc_res : SACD_INVALID_FORMAT;
    }

    ctx->current_channel_type = ctx->mc_area_toc ? MULTI_CHANNEL : TWO_CHANNEL;
    ctx->initialized = true;
    return SACD_OK;
}

int sacd_init(sacd_t *ctx, const char *filename, unsigned int master_toc_nr,
              unsigned int area_toc_nr)
{
    sacd_input_t *input = NULL;
    int res;

    if (!ctx || !filename) {
        return SACD_INVALID_ARGUMENT;
    }

    sacd_close(ctx);
    res = sacd_input_open(filename, &input);
    if (res != SACD_INPUT_OK) {
        return res == SACD_INPUT_ERR_OUT_OF_MEMORY ? SACD_MEMORY_ALLOCATION_ERROR : SACD_IO_ERROR;
    }
    return sacd_init_input(ctx, input, master_toc_nr, area_toc_nr);
}

int sacd_init_input(sacd_t *ctx, sacd_input_t *input, unsigned int master_toc_nr,
                    unsigned int area_toc_nr)
{
    int res;

    if (!ctx || !input) {
        sacd_input_close(input);
        return SACD_INVALID_ARGUMENT;
    }

    sacd_close(ctx);
    ctx->input = input;
    res = open_disc(ctx, master_toc_nr, area_toc_nr);
    if (res != SACD_OK) {
        sacd_close(ctx);
    } else {
        sa_log(NULL, SA_LOG_VERBOSE, "sacd: opened a disc of %" PRIu32 " sectors\n",
               sacd_input_total_sectors(input));
    }
    return res;
}

int sacd_close(sacd_t *ctx)
{
    if (!ctx) {
        return SACD_INVALID_ARGUMENT;
    }

    /* The frame readers inside the areas refer to the input */
    sacd_area_toc_destroy(ctx->st_area_toc);
    sacd_area_toc_destroy(ctx->mc_area_toc);
    sacd_master_toc_destroy(ctx->master_toc);
    sacd_input_close(ctx->input);
    memset(ctx, 0, sizeof(*ctx));

    return SACD_OK;
}

/**
 * @brief Selects which audio area (channel type) to use for subsequent operations.
 *
 * SACD discs may contain separate 2-channel stereo and multi-channel (5.1) areas.
 * This function selects which area to use for all subsequent track and audio data operations.
 * All API calls that depend on the Area TOC will automatically route to the selected area.
 *
 * @param[in,out] ctx          Pointer to the sacd_t context
 * @param[in]     channel_type Channel type to select (TWO_CHANNEL or MULTI_CHANNEL)
 * @return SACD_OK on success, SACD_UNINITIALIZED or SACD_NOT_AVAILABLE on error
 */
int sacd_select_channel_type(sacd_t *ctx, channel_t channel_type)
{
    if (!ctx || !ctx->initialized)
    {
        return (SACD_UNINITIALIZED);
    }

    /* Verify that the requested channel type is available on this disc */
    switch (channel_type)
    {
    case TWO_CHANNEL:
        if (!ctx->st_area_toc)
        {
            return (SACD_NOT_AVAILABLE);  /* No 2-channel area on this disc */
        }
        break;
    case MULTI_CHANNEL:
        if (!ctx->mc_area_toc)
        {
            return (SACD_NOT_AVAILABLE);  /* No multi-channel area on this disc */
        }
        break;
    default:
        return (SACD_NOT_AVAILABLE);  /* Invalid channel type */
    }

    /* Set the current channel type - all subsequent Area TOC calls will route to this area */
    ctx->current_channel_type = channel_type;
    return SACD_OK;
}

/**
 * @brief Queries which audio areas (channel types) are available on the disc.
 *
 * Returns an array of available channel types. Multi-channel areas are returned first
 * if present, followed by 2-channel.
 *
 * @param[in]     ctx             Pointer to the sacd_t context
 * @param[out]    channel_types   Array to receive available channel types
 * @param[in,out] nr_types        Input: size of channel_types array
 *                                Output: number of available types found
 * @return SACD_OK on success, SACD_UNINITIALIZED if reader not initialized
 */
int sacd_get_available_channel_types(sacd_t *ctx,
                                              channel_t *channel_types,
                                              uint16_t *nr_types)
{
    uint16_t channel_type_count;

    if (!ctx || !ctx->initialized)
    {
        return (SACD_UNINITIALIZED);
    }
    if (!channel_types || !nr_types)
    {
        return (SACD_INVALID_ARGUMENT);
    }

    channel_type_count = 0;

    /* Return early if output array has no capacity */
    if (*nr_types == 0)
    {
        return SACD_OK;
    }

    /* Add multi-channel first if available and there's space in the output array */
    if (*nr_types > 0)
    {
        if (ctx->mc_area_toc)
        {
            channel_types[channel_type_count++] = MULTI_CHANNEL;
        }
    }

    /* Add 2-channel if available and there's space in the output array */
    if (*nr_types > channel_type_count)
    {
        if (ctx->st_area_toc)
        {
            channel_types[channel_type_count++] = TWO_CHANNEL;
        }
    }

    /* Return the actual number of types found */
    *nr_types = channel_type_count;
    return SACD_OK;
}

/* ========================================================================
 * Delegation Functions - Master TOC and Area TOC
 * ========================================================================
 *
 * The remaining functions in this file follow a simple delegation pattern:
 *
 * 1. **Disc-Level Functions** delegate to the Master TOC:
 *    - sacd_get_disc_*()
 *    - sacd_get_album_*()
 *    - sacd_get_master_*()
 *    These query disc-wide metadata like catalog numbers, album info, and genres.
 *
 * 2. **Area-Level Functions** delegate to the currently selected Area TOC:
 *    - sacd_get_area_*()
 *    - sacd_get_track_*()
 *    - sacd_get_sample_*()
 *    - sacd_get_frame_*()
 *    - sacd_get_channel_*()
 *    These query area-specific metadata (2-channel or multi-channel) and track information.
 *
 * 3. **Audio Data Functions** delegate to the currently selected Area TOC:
 *    - sacd_get_sound_data()
 *    - sacd_get_supplementary_data()
 *    - sacd_get_sector_nr_*()
 *    These handle audio frame extraction and sector mapping.
 *
 * All functions follow this pattern:
 *    1. Validate ctx and ctx->initialized
 *    2. Call the corresponding master_toc_* or area_toc_* function
 *    3. Return the result
 *
 * The sacd_get_selected_area_toc() helper function automatically routes
 * to either st_area_toc (2-channel) or mc_area_toc (multi-channel) based on
 * the current_channel_type setting.
 * ======================================================================== */

/* ========================================================================
 * Disc-Level Information (Master TOC delegation)
 * ======================================================================== */

/** @brief Delegate to Master TOC: Get SACD spec version */
int sacd_get_disc_spec_version(sacd_t *ctx, uint8_t *major, uint8_t *minor)
{
    sacd_version_t version;

    if (!ctx || !major || !minor)
        return (SACD_INVALID_ARGUMENT);

    if (!ctx->initialized)
        return (SACD_UNINITIALIZED);

    version = sacd_master_toc_get_sacd_version(ctx->master_toc);
    *major = version.major;
    *minor = version.minor;
    return SACD_OK;
}

/** @brief Delegate to Master TOC: Get number of discs in album */
int sacd_get_album_disc_count(sacd_t *ctx, uint16_t *num_disc)
{
    if (!ctx || !num_disc)
        return (SACD_INVALID_ARGUMENT);

    if (!ctx->initialized)
        return (SACD_UNINITIALIZED);

    *num_disc = sacd_master_toc_get_album_size(ctx->master_toc);
    return SACD_OK;
}

/** @brief Delegate to Master TOC: Get disc sequence number */
int sacd_get_disc_sequence_num(sacd_t *ctx, uint16_t *disc_sequence_num)
{
    if (!ctx || !disc_sequence_num)
        return (SACD_INVALID_ARGUMENT);

    if (!ctx->initialized)
        return (SACD_UNINITIALIZED);

    *disc_sequence_num = sacd_master_toc_get_disc_sequence_num(ctx->master_toc);
    return SACD_OK;
}

/** @brief Delegate to Master TOC: Get album catalog number */
int sacd_get_album_catalog_num(sacd_t *ctx, const char **album_catalog_num)
{
    if (!ctx || !album_catalog_num)
        return (SACD_INVALID_ARGUMENT);

    if (!ctx->initialized)
        return (SACD_UNINITIALIZED);

    *album_catalog_num = sacd_master_toc_get_album_catalog_num(ctx->master_toc);
    return SACD_OK;
}

/** @brief Delegate to Master TOC: Check if disc is hybrid SACD */
int sacd_get_disc_is_hybrid(sacd_t *ctx, bool *hybrid)
{
    if (!ctx || !hybrid)
        return (SACD_INVALID_ARGUMENT);

    if (!ctx->initialized)
        return (SACD_UNINITIALIZED);

    *hybrid = sacd_master_toc_is_disc_hybrid(ctx->master_toc);
    return SACD_OK;
}

/** @brief Delegate to Master TOC: Get manufacturer info */
int sacd_get_disc_manufacturer_info(sacd_t *ctx, const char **manufacturer_info)
{
    if (!ctx || !manufacturer_info)
        return (SACD_INVALID_ARGUMENT);

    if (!ctx->initialized)
        return (SACD_UNINITIALIZED);

    *manufacturer_info = sacd_master_toc_get_manufacturer_info(ctx->master_toc);
    return SACD_OK;
}

/** @brief Delegate to Master TOC: Get disc catalog number */
int sacd_get_disc_catalog_num(sacd_t *ctx, const char **disc_catalog_num)
{
    if (!ctx || !disc_catalog_num)
        return (SACD_INVALID_ARGUMENT);

    if (!ctx->initialized)
        return (SACD_UNINITIALIZED);

    *disc_catalog_num = sacd_master_toc_get_disc_catalog_num(ctx->master_toc);
    return SACD_OK;
}

/** @brief Delegate to Master TOC: Get album genre (validates 1-4 range) */
int sacd_get_album_genre(sacd_t *ctx, uint16_t genre_nr,
                                   uint8_t *genre_table, uint16_t *genre_index)
{
    if (!ctx || !genre_table || !genre_index)
        return (SACD_INVALID_ARGUMENT);

    if (!ctx->initialized)
        return (SACD_UNINITIALIZED);

    if ((genre_nr < 1) || (genre_nr > 4))  /* Albums may have up to 4 genres */
        return (SACD_INVALID_ARGUMENT);

    sacd_master_toc_get_album_genre(ctx->master_toc, genre_nr, genre_table, genre_index);
    return SACD_OK;
}

/** @brief Delegate to Master TOC: Get disc genre (validates 1-4 range) */
int sacd_get_disc_genre(sacd_t *ctx, uint16_t genre_nr,
                                  uint8_t *genre_table, uint16_t *genre_index)
{
    if (!ctx || !genre_table || !genre_index)
        return (SACD_INVALID_ARGUMENT);

    if (!ctx->initialized)
        return (SACD_UNINITIALIZED);

    if ((genre_nr < 1) || (genre_nr > 4))  /* Discs may have up to 4 genres */
        return (SACD_INVALID_ARGUMENT);

    sacd_master_toc_get_disc_genre(ctx->master_toc, genre_nr, genre_table, genre_index);
    return SACD_OK;
}

/** @brief Delegate to Master TOC: Get disc date (year/month/day) */
int sacd_get_disc_date(sacd_t *ctx, uint16_t *year,
                                 uint8_t *month, uint8_t *day)
{
    if (!ctx || !year || !month || !day)
        return (SACD_INVALID_ARGUMENT);

    if (!ctx->initialized)
        return (SACD_UNINITIALIZED);

    sacd_master_toc_get_disc_date(ctx->master_toc, year, month, day);
    return SACD_OK;
}

/* ========================================================================
 * Disc-Level Text Information (Master TOC delegation)
 * ======================================================================== */

/** @brief Delegate to Area TOC: Get total area play time */
int sacd_get_total_area_play_time(sacd_t *ctx, uint32_t *total_area_play_time)
{
    area_toc_t *area_toc;

    if (!ctx || !total_area_play_time)
        return (SACD_INVALID_ARGUMENT);

    if (!ctx->initialized)
        return (SACD_UNINITIALIZED);

    area_toc = sacd_get_selected_area_toc(ctx);
    if (!area_toc)
        return (SACD_NOT_AVAILABLE);

    *total_area_play_time = sacd_area_toc_get_total_play_time(area_toc);
    return SACD_OK;
}

/** @brief Delegate to Master TOC: Get number of text channels (languages) */
int sacd_get_master_text_channel_count(sacd_t *ctx, uint8_t *num_text_channels)
{
    if (!ctx || !num_text_channels)
        return (SACD_INVALID_ARGUMENT);

    if (!ctx->initialized)
        return (SACD_UNINITIALIZED);

    *num_text_channels = sacd_master_toc_get_text_channel_count(ctx->master_toc);
    return SACD_OK;
}

/** @brief Delegate to Master TOC: Get text channel language and character set */
int sacd_get_master_text_channel_info(sacd_t *ctx, uint8_t text_channel_nr,
                                              const char **language_code, uint8_t *character_set_code)
{
    int res;
    char *temp_language_code;

    if (!ctx || !language_code || !character_set_code || text_channel_nr < 1)
        return (SACD_INVALID_ARGUMENT);

    if (!ctx->initialized)
        return (SACD_UNINITIALIZED);

    /* Validate text channel number (1-based, max 8 channels) */
    if ((sacd_master_toc_get_text_channel_count(ctx->master_toc) < text_channel_nr))
        return (SACD_INVALID_ARGUMENT);

    res = sacd_master_toc_get_text_channel_info(ctx->master_toc, text_channel_nr,
                                            &temp_language_code, character_set_code);

    if (res == SACD_MASTER_TOC_OK)
        *language_code = temp_language_code;  /* 2-character ISO 639 code */
    return from_master_toc_error(res);
}

/** @brief Delegate to Master TOC: Get album text (validates channel number) */
int sacd_get_album_text(sacd_t *ctx, uint8_t text_channel_nr,
                                  album_text_type_t text_type, const char **album_text)
{
    if (!ctx || !album_text || text_channel_nr < 1)
        return (SACD_INVALID_ARGUMENT);

    if (!ctx->initialized)
        return (SACD_UNINITIALIZED);

    /* Validate text channel number (1-based, max 8 channels) */
    if ((sacd_master_toc_get_text_channel_count(ctx->master_toc) < text_channel_nr))
        return (SACD_INVALID_ARGUMENT);

    *album_text = sacd_master_toc_get_album_text(ctx->master_toc, text_channel_nr, text_type);
    return SACD_OK;
}

/** @brief Delegate to Master TOC: Get disc text (validates channel number) */
int sacd_get_disc_text(sacd_t *ctx, uint8_t text_channel_nr,
                                 album_text_type_t text_type, const char **disc_text)
{
    if (!ctx || !disc_text || text_channel_nr < 1)
        return (SACD_INVALID_ARGUMENT);

    if (!ctx->initialized)
        return (SACD_UNINITIALIZED);

    /* Validate text channel number (1-based, max 8 channels) */
    if ((sacd_master_toc_get_text_channel_count(ctx->master_toc) < text_channel_nr))
        return (SACD_INVALID_ARGUMENT);

    *disc_text = sacd_master_toc_get_disc_text(ctx->master_toc, text_channel_nr, text_type);
    return SACD_OK;
}

/* ========================================================================
 * Area-Level Information (Area TOC delegation)
 * ======================================================================== */

/** @brief Delegate to Area TOC: Get SACD spec version for selected area */
int sacd_get_area_spec_version(sacd_t *ctx, uint8_t *major, uint8_t *minor)
{
    area_toc_t *area_toc;
    sacd_version_t version;

    if (!ctx || !major || !minor)
        return (SACD_INVALID_ARGUMENT);

    if (!ctx->initialized)
        return (SACD_UNINITIALIZED);

    area_toc = sacd_get_selected_area_toc(ctx);
    if (!area_toc)
        return (SACD_NOT_AVAILABLE);

    version = sacd_area_toc_get_version(area_toc);
    *major = version.major;
    *minor = version.minor;
    return SACD_OK;
}

/** @brief Delegate to Area TOC: Get sample frequency (typically 2822400 Hz) */
int sacd_get_area_sample_frequency(sacd_t *ctx, uint32_t *sample_frequency)
{
    area_toc_t *area_toc;

    if (!ctx || !sample_frequency)
        return (SACD_INVALID_ARGUMENT);

    if (!ctx->initialized)
        return (SACD_UNINITIALIZED);

    area_toc = sacd_get_selected_area_toc(ctx);
    if (!area_toc)
        return (SACD_NOT_AVAILABLE);

    *sample_frequency = sacd_area_toc_get_sample_frequency(area_toc);
    return SACD_OK;
}

/** @brief Delegate to Area TOC: Get sample frequency code (4 = 64*44100 Hz) */
int sacd_get_area_sample_frequency_code(sacd_t *ctx, uint8_t *sample_frequency_code)
{
    area_toc_t *area_toc;

    if (!ctx || !sample_frequency_code)
        return (SACD_INVALID_ARGUMENT);

    if (!ctx->initialized)
        return (SACD_UNINITIALIZED);

    area_toc = sacd_get_selected_area_toc(ctx);
    if (!area_toc)
        return (SACD_NOT_AVAILABLE);

    *sample_frequency_code = sacd_area_toc_get_sample_frequency_code(area_toc);
    return SACD_OK;
}

/** @brief Delegate to Area TOC: Get frame format (0=DST, 2=DSD 3-in-14, 3=DSD 3-in-16) */
int sacd_get_area_frame_format_code(sacd_t *ctx, uint8_t *frame_format)
{
    area_toc_t *area_toc;

    if (!ctx || !frame_format)
        return (SACD_INVALID_ARGUMENT);

    if (!ctx->initialized)
        return (SACD_UNINITIALIZED);

    area_toc = sacd_get_selected_area_toc(ctx);
    if (!area_toc)
        return (SACD_NOT_AVAILABLE);

    *frame_format = sacd_area_toc_get_frame_format(area_toc);
    return SACD_OK;
}

/** @brief Delegate to Area TOC: Get maximum byte rate */
int sacd_get_area_max_byte_rate(sacd_t *ctx, uint32_t *max_byte_rate)
{
    area_toc_t *area_toc;

    if (!ctx || !max_byte_rate)
        return (SACD_INVALID_ARGUMENT);

    if (!ctx->initialized)
        return (SACD_UNINITIALIZED);

    area_toc = sacd_get_selected_area_toc(ctx);
    if (!area_toc)
        return (SACD_NOT_AVAILABLE);

    *max_byte_rate = sacd_area_toc_get_max_byte_rate(area_toc);
    return SACD_OK;
}

/** @brief Delegate to Area TOC: Get loudspeaker configuration */
int sacd_get_area_loudspeaker_config(sacd_t *ctx, uint8_t *loudspeaker_config,
                                          uint8_t *usage_ch4)
{
    area_toc_t *area_toc;

    if (!ctx || !loudspeaker_config || !usage_ch4)
        return (SACD_INVALID_ARGUMENT);

    if (!ctx->initialized)
        return (SACD_UNINITIALIZED);

    area_toc = sacd_get_selected_area_toc(ctx);
    if (!area_toc)
        return (SACD_NOT_AVAILABLE);

    sacd_area_toc_get_loudspeaker_config(area_toc, loudspeaker_config, usage_ch4);
    return SACD_OK;
}

/* Get area mute flags */
int sacd_get_area_mute_flags(sacd_t *ctx, uint8_t *area_mute_flags)
{
    area_toc_t *area_toc;

    if (!ctx || !area_mute_flags)
        return (SACD_INVALID_ARGUMENT);

    if (!ctx->initialized)
        return (SACD_UNINITIALIZED);

    area_toc = sacd_get_selected_area_toc(ctx);
    if (!area_toc)
        return (SACD_NOT_AVAILABLE);

    *area_mute_flags = sacd_area_toc_get_mute_flags(area_toc);
    return SACD_OK;
}

/* Get max available channels */
int sacd_get_area_max_available_channels(sacd_t *ctx, uint8_t *max_available_channels)
{
    area_toc_t *area_toc;

    if (!ctx || !max_available_channels)
        return (SACD_INVALID_ARGUMENT);

    if (!ctx->initialized)
        return (SACD_UNINITIALIZED);

    area_toc = sacd_get_selected_area_toc(ctx);
    if (!area_toc)
        return (SACD_NOT_AVAILABLE);

    *max_available_channels = sacd_area_toc_get_max_available_channels(area_toc);
    return SACD_OK;
}

/* Get area track attribute (copy protection flags) */
int sacd_get_area_track_attribute(sacd_t *ctx, uint8_t *area_track_attribute)
{
    area_toc_t *area_toc;

    if (!ctx || !area_track_attribute)
        return (SACD_INVALID_ARGUMENT);

    if (!ctx->initialized)
        return (SACD_UNINITIALIZED);

    area_toc = sacd_get_selected_area_toc(ctx);
    if (!area_toc)
        return (SACD_NOT_AVAILABLE);

    *area_track_attribute = sacd_area_toc_get_copy_protection_flags(area_toc);
    return SACD_OK;
}

/* Get number of area text channels */
int sacd_get_area_text_channel_count(sacd_t *ctx, uint8_t *num_text_channels)
{
    area_toc_t *area_toc;

    if (!ctx || !num_text_channels)
        return (SACD_INVALID_ARGUMENT);

    if (!ctx->initialized)
        return (SACD_UNINITIALIZED);

    area_toc = sacd_get_selected_area_toc(ctx);
    if (!area_toc)
        return (SACD_NOT_AVAILABLE);

    *num_text_channels = sacd_area_toc_get_text_channel_count(area_toc);
    return SACD_OK;
}

/* Get area text channel info */
int sacd_get_area_text_channel_info(sacd_t *ctx, uint8_t text_channel_nr,
                                            const char **language_code, uint8_t *character_set_code)
{
    int res;
    char *temp_language_code;
    area_toc_t *area_toc;

    if (!ctx || !language_code || !character_set_code || text_channel_nr < 1)
        return (SACD_INVALID_ARGUMENT);

    if (!ctx->initialized)
        return (SACD_UNINITIALIZED);

    area_toc = sacd_get_selected_area_toc(ctx);
    if (!area_toc)
        return (SACD_NOT_AVAILABLE);

    if ((sacd_area_toc_get_text_channel_count(area_toc) < text_channel_nr))
        return (SACD_INVALID_ARGUMENT);

    res = sacd_area_toc_get_text_channel_info(area_toc, text_channel_nr,
                                            &temp_language_code, character_set_code);

    if (res == SACD_AREA_TOC_OK)
        *language_code = temp_language_code;  /* 2-character ISO 639 code */
    return from_area_toc_error(res);
}

/* Get area text */
int sacd_get_area_text(sacd_t *ctx, uint8_t text_channel_nr,
                                 area_text_type_t text_type, const char **area_text)
{
    area_toc_t *area_toc;

    if (!ctx || !area_text || text_channel_nr < 1)
        return (SACD_INVALID_ARGUMENT);

    if (!ctx->initialized)
        return (SACD_UNINITIALIZED);

    area_toc = sacd_get_selected_area_toc(ctx);
    if (!area_toc)
        return (SACD_NOT_AVAILABLE);

    if ((sacd_area_toc_get_text_channel_count(area_toc) < text_channel_nr))
        return (SACD_INVALID_ARGUMENT);

    *area_text = sacd_area_toc_get_area_text(area_toc, text_channel_nr, text_type);
    return SACD_OK;
}

/* Get number of tracks */
int sacd_get_track_count(sacd_t *ctx, uint8_t *num_tracks)
{
    area_toc_t *area_toc;

    if (!ctx || !num_tracks)
        return (SACD_INVALID_ARGUMENT);

    if (!ctx->initialized)
        return (SACD_UNINITIALIZED);

    area_toc = sacd_get_selected_area_toc(ctx);
    if (!area_toc)
        return (SACD_NOT_AVAILABLE);

    *num_tracks = sacd_area_toc_get_track_count(area_toc);
    return SACD_OK;
}

/* Get number of track indexes */
int sacd_get_track_index_count(sacd_t *ctx, uint8_t track_num,
                                        uint8_t *num_indexes)
{
    area_toc_t *area_toc;

    if (!ctx || !num_indexes || track_num < 1)
        return (SACD_INVALID_ARGUMENT);

    if (!ctx->initialized)
        return (SACD_UNINITIALIZED);

    area_toc = sacd_get_selected_area_toc(ctx);
    if (!area_toc)
        return (SACD_NOT_AVAILABLE);

    if ((sacd_area_toc_get_track_count(area_toc) < track_num))
        return (SACD_INVALID_ARGUMENT);

    *num_indexes = sacd_area_toc_get_track_index_count(area_toc, track_num);
    return SACD_OK;
}

/* Get track ISRC number */
int sacd_get_track_isrc_num(sacd_t *ctx, uint8_t track_num,
                                     area_isrc_t *isrc)
{
    area_toc_t *area_toc;

    if (!ctx || !isrc || track_num < 1)
        return (SACD_INVALID_ARGUMENT);

    if (!ctx->initialized)
        return (SACD_UNINITIALIZED);

    area_toc = sacd_get_selected_area_toc(ctx);
    if (!area_toc)
        return (SACD_NOT_AVAILABLE);

    if ((sacd_area_toc_get_track_count(area_toc) < track_num))
        return (SACD_INVALID_ARGUMENT);

    *isrc = sacd_area_toc_get_track_isrc_num(area_toc, track_num);

    return SACD_OK;
}

/* Get track mode */
int sacd_get_track_mode(sacd_t *ctx, uint8_t track_num,
                                  uint8_t *track_mode)
{
    area_toc_t *area_toc;

    if (!ctx || !track_mode || track_num < 1)
        return (SACD_INVALID_ARGUMENT);

    if (!ctx->initialized)
        return (SACD_UNINITIALIZED);

    area_toc = sacd_get_selected_area_toc(ctx);
    if (!area_toc)
        return (SACD_NOT_AVAILABLE);

    if ((sacd_area_toc_get_track_count(area_toc) < track_num))
        return (SACD_INVALID_ARGUMENT);

    *track_mode = sacd_area_toc_get_track_mode(area_toc, track_num);
    return SACD_OK;
}

/* Get track flags */
int sacd_get_track_flags(sacd_t *ctx, uint8_t track_num,
                                   bool *track_flag_tmf1,
                                   bool *track_flag_tmf2,
                                   bool *track_flag_tmf3,
                                   bool *track_flag_tmf4,
                                   bool *track_flag_ilp)
{
    area_toc_t *area_toc;

    if (!ctx || !track_flag_tmf1 || !track_flag_tmf2 || !track_flag_tmf3 ||
        !track_flag_tmf4 || !track_flag_ilp || track_num < 1)
        return (SACD_INVALID_ARGUMENT);

    if (!ctx->initialized)
        return (SACD_UNINITIALIZED);

    area_toc = sacd_get_selected_area_toc(ctx);
    if (!area_toc)
        return (SACD_NOT_AVAILABLE);

    if ((sacd_area_toc_get_track_count(area_toc) < track_num))
        return (SACD_INVALID_ARGUMENT);

    *track_flag_tmf1 = sacd_area_toc_get_track_flag_mute1(area_toc, track_num);
    *track_flag_tmf2 = sacd_area_toc_get_track_flag_mute2(area_toc, track_num);
    *track_flag_tmf3 = sacd_area_toc_get_track_flag_mute3(area_toc, track_num);
    *track_flag_tmf4 = sacd_area_toc_get_track_flag_mute4(area_toc, track_num);
    *track_flag_ilp = sacd_area_toc_get_track_flag_ilp(area_toc, track_num);

    return SACD_OK;
}

/* Get track genre */
int sacd_get_track_genre(sacd_t *ctx, uint8_t track_num,
                                   uint8_t *genre_table, uint16_t *genre_index)
{
    area_toc_t *area_toc;

    if (!ctx || !genre_table || !genre_index || track_num < 1)
        return (SACD_INVALID_ARGUMENT);

    if (!ctx->initialized)
        return (SACD_UNINITIALIZED);

    area_toc = sacd_get_selected_area_toc(ctx);
    if (!area_toc)
        return (SACD_NOT_AVAILABLE);

    if ((sacd_area_toc_get_track_count(area_toc) < track_num))
        return (SACD_INVALID_ARGUMENT);

    sacd_area_toc_get_track_genre(area_toc, track_num, genre_table, genre_index);
    return SACD_OK;
}

/* Get track text */
int sacd_get_track_text(sacd_t *ctx, uint8_t track_num,
                                  uint8_t text_channel_nr, track_type_t text_item,
                                  const char **track_text)
{
    area_toc_t *area_toc;

    if (!ctx || !track_text || track_num < 1)
        return (SACD_INVALID_ARGUMENT);

    if (!ctx->initialized)
        return (SACD_UNINITIALIZED);

    area_toc = sacd_get_selected_area_toc(ctx);
    if (!area_toc)
        return (SACD_NOT_AVAILABLE);

    if ((sacd_area_toc_get_track_count(area_toc) < track_num))
        return (SACD_INVALID_ARGUMENT);

    *track_text = sacd_area_toc_get_track_text(area_toc, track_num, text_channel_nr, text_item);
    return *track_text ? SACD_OK : SACD_ITEM_NOT_AVAILABLE;
}

/* Get track sectors */
int sacd_get_track_sectors(sacd_t *ctx, uint8_t track_num,
                                     uint32_t *start_sector_nr, uint32_t *num_sectors)
{
    area_toc_t *area_toc;

    if (!ctx || !start_sector_nr || !num_sectors || track_num < 1)
        return (SACD_INVALID_ARGUMENT);

    if (!ctx->initialized)
        return (SACD_UNINITIALIZED);

    area_toc = sacd_get_selected_area_toc(ctx);
    if (!area_toc)
        return (SACD_NOT_AVAILABLE);

    if ((sacd_area_toc_get_track_count(area_toc) < track_num))
        return (SACD_INVALID_ARGUMENT);

    sacd_area_toc_get_track_sectors(area_toc, track_num, start_sector_nr, num_sectors);
    return SACD_OK;
}

/* Get track frame length */
int sacd_get_track_frame_length(sacd_t *ctx, uint8_t track_num,
                                         uint32_t *track_frame_length)
{
    area_toc_t *area_toc;

    if (!ctx || !track_frame_length || track_num < 1)
        return (SACD_INVALID_ARGUMENT);

    if (!ctx->initialized)
        return (SACD_UNINITIALIZED);

    area_toc = sacd_get_selected_area_toc(ctx);
    if (!area_toc)
        return (SACD_NOT_AVAILABLE);

    if ((sacd_area_toc_get_track_count(area_toc) < track_num))
        return (SACD_INVALID_ARGUMENT);

    *track_frame_length = sacd_area_toc_get_track_frame_length(area_toc, track_num);
    return SACD_OK;
}

/* Get index start */
int sacd_get_track_index_start(sacd_t *ctx, uint8_t track_num,
                                   uint8_t index_num, uint32_t *index_start)
{
    area_toc_t *area_toc;

    if (!ctx || !index_start || track_num < 1 || index_num < 1)
        return (SACD_INVALID_ARGUMENT);

    if (!ctx->initialized)
        return (SACD_UNINITIALIZED);

    area_toc = sacd_get_selected_area_toc(ctx);
    if (!area_toc)
        return (SACD_NOT_AVAILABLE);

    if ((sacd_area_toc_get_track_count(area_toc) < track_num))
        return (SACD_INVALID_ARGUMENT);

    if ((sacd_area_toc_get_track_index_count(area_toc, track_num) < index_num))
        return (SACD_INVALID_ARGUMENT);

    *index_start = sacd_area_toc_get_index_start(area_toc, track_num, index_num);
    return SACD_OK;
}

/* Get index end */
int sacd_get_track_index_end(sacd_t *ctx, uint8_t track_num,
                                 uint8_t index_num, uint32_t *index_end)
{
    area_toc_t *area_toc;

    if (!ctx || !index_end || track_num < 1 || index_num < 1)
        return (SACD_INVALID_ARGUMENT);

    if (!ctx->initialized)
        return (SACD_UNINITIALIZED);

    area_toc = sacd_get_selected_area_toc(ctx);
    if (!area_toc)
        return (SACD_NOT_AVAILABLE);

    if ((sacd_area_toc_get_track_count(area_toc) < track_num))
        return (SACD_INVALID_ARGUMENT);

    if ((sacd_area_toc_get_track_index_count(area_toc, track_num) < index_num))
        return (SACD_INVALID_ARGUMENT);

    *index_end = sacd_area_toc_get_index_end(area_toc, track_num, index_num);
    return SACD_OK;
}

/* Get track pause */
int sacd_get_track_pause(sacd_t *ctx, uint8_t track_num,
                                   uint32_t *track_pause)
{
    area_toc_t *area_toc;

    if (!ctx || !track_pause || track_num < 1)
        return (SACD_INVALID_ARGUMENT);

    if (!ctx->initialized)
        return (SACD_UNINITIALIZED);

    area_toc = sacd_get_selected_area_toc(ctx);
    if (!area_toc)
        return (SACD_NOT_AVAILABLE);

    if ((sacd_area_toc_get_track_count(area_toc) < track_num))
        return (SACD_INVALID_ARGUMENT);

    *track_pause = sacd_area_toc_get_track_pause(area_toc, track_num);
    return SACD_OK;
}

/* Get frame type */
int sacd_get_area_frame_format_enum(sacd_t *ctx, frame_format_t *frame_type)
{
    area_toc_t *area_toc;

    if (!ctx || !frame_type)
        return (SACD_INVALID_ARGUMENT);

    if (!ctx->initialized)
        return (SACD_UNINITIALIZED);

    area_toc = sacd_get_selected_area_toc(ctx);
    if (!area_toc)
        return (SACD_NOT_AVAILABLE);

    *frame_type = sacd_area_toc_get_frame_format_enum(area_toc);
    return SACD_OK;
}

/* Get number of channels */
int sacd_get_area_channel_count(sacd_t *ctx, uint16_t *channel_count)
{
    area_toc_t *area_toc;

    if (!ctx || !channel_count)
        return (SACD_INVALID_ARGUMENT);

    if (!ctx->initialized)
        return (SACD_UNINITIALIZED);

    area_toc = sacd_get_selected_area_toc(ctx);
    if (!area_toc)
        return (SACD_NOT_AVAILABLE);

    *channel_count = sacd_area_toc_get_channel_count(area_toc);
    return SACD_OK;
}

/* Get track offset */
int sacd_get_area_track_offset(sacd_t *ctx, uint8_t *track_offset)
{
    area_toc_t *area_toc;

    if (!ctx || !track_offset)
        return (SACD_INVALID_ARGUMENT);

    if (!ctx->initialized)
        return (SACD_UNINITIALIZED);

    area_toc = sacd_get_selected_area_toc(ctx);
    if (!area_toc)
        return (SACD_NOT_AVAILABLE);

    *track_offset = sacd_area_toc_get_track_offset(area_toc);
    return SACD_OK;
}

/* Get sector number for frame */
int sacd_get_frame_sector_range(sacd_t *ctx, uint32_t frame_nr,
                                      uint32_t *start_sector_nr, int *num_sectors)
{
    area_toc_t *area_toc;

    if (!ctx || !start_sector_nr || !num_sectors)
        return (SACD_INVALID_ARGUMENT);

    if (!ctx->initialized)
        return (SACD_UNINITIALIZED);

    area_toc = sacd_get_selected_area_toc(ctx);
    if (!area_toc)
        return (SACD_NOT_AVAILABLE);

    if (frame_nr >= sacd_area_toc_get_total_play_time(area_toc))
        return (SACD_INVALID_ARGUMENT);

    if (sacd_frame_reader_get_sectors(area_toc->frame_reader, frame_nr, start_sector_nr,
                                      num_sectors) != SACD_FRAME_READER_OK)
        return (SACD_IO_ERROR);

    return SACD_OK;
}

/* Get total sectors on disc */
int sacd_get_total_sectors(sacd_t *ctx, uint32_t *total_sectors)
{
    if (!ctx || !total_sectors)
        return (SACD_INVALID_ARGUMENT);

    if (!ctx->initialized)
        return (SACD_UNINITIALIZED);

    *total_sectors = sacd_input_total_sectors(ctx->input);
    return (SACD_OK);
}

/* Between the TOC copies of an area that could not be used, whether to decrypt is not known */
static bool is_in_damaged_area(const sacd_t *ctx, uint32_t sector_pos, uint32_t sector_count)
{
    const master_toc_t *toc = ctx->master_toc;
    const uint64_t end = (uint64_t)sector_pos + sector_count;

    return (!ctx->st_area_toc && end > (uint64_t)toc->st_toc_area1_start + toc->st_toc_area_length &&
            sector_pos < toc->st_toc_area2_start) ||
           (!ctx->mc_area_toc && end > (uint64_t)toc->mc_toc_area1_start + toc->mc_toc_area_length &&
            sector_pos < toc->mc_toc_area2_start);
}

/* Read raw sectors from disc */
int sacd_read_raw_sectors(sacd_t *ctx, uint32_t sector_pos,
                                 uint32_t sector_count, uint8_t *buffer,
                                 uint32_t *sectors_read)
{
    const area_toc_t *areas[2];

    if (!ctx || !buffer || !sectors_read)
        return (SACD_INVALID_ARGUMENT);

    *sectors_read = 0;
    if (!ctx->initialized)
        return (SACD_UNINITIALIZED);

    if (sacd_input_is_encrypted(ctx->input) && is_in_damaged_area(ctx, sector_pos, sector_count)) {
        sa_log(NULL, SA_LOG_ERROR,
               "sacd: cannot decrypt sector %" PRIu32 ", the TOC of its area is damaged\n",
               sector_pos);
        return (SACD_IO_ERROR);
    }

    if (sacd_input_read_sectors(ctx->input, sector_pos, sector_count, buffer,
                                sectors_read) != SACD_INPUT_OK) {
        /* The sectors before the unreadable one are not decrypted */
        *sectors_read = 0;
        return (SACD_IO_ERROR);
    }

    /* A read can straddle the edge of an encrypted area */
    areas[0] = ctx->st_area_toc;
    areas[1] = ctx->mc_area_toc;
    for (int i = 0; i < 2; i++) {
        const area_toc_t *area = areas[i];
        uint64_t first, end;
        int res;

        if (!area || area->frame_format != FRAME_FORMAT_DST)
            continue;

        first = SAMAX(sector_pos, area->track_area_start);
        end = SAMIN((uint64_t)sector_pos + *sectors_read, (uint64_t)area->track_area_end + 1);
        if (first >= end)
            continue;

        res = sacd_input_decrypt(ctx->input, buffer + (first - sector_pos) * SACD_LSN_SIZE,
                                 (uint32_t)(end - first));
        if (res != SACD_INPUT_OK && res != SACD_INPUT_ERR_NOT_SUPPORTED) {
            *sectors_read = 0;
            return (SACD_IO_ERROR);
        }
    }

    return SACD_OK;
}

int sacd_get_current_frame_num(sacd_t *ctx, uint32_t *frame_num)
{
    if (!ctx || !frame_num)
        return (SACD_INVALID_ARGUMENT);

    if (!ctx->initialized)
        return (SACD_UNINITIALIZED);

    *frame_num = ctx->current_frame[ctx->current_channel_type];
    return SACD_OK;
}

int sacd_set_current_frame_num(sacd_t *ctx, uint32_t frame_num)
{
    if (!ctx)
        return (SACD_INVALID_ARGUMENT);

    if (!ctx->initialized)
        return (SACD_UNINITIALIZED);

    if (frame_num > sacd_area_toc_get_total_play_time(sacd_get_selected_area_toc(ctx)))
        return (SACD_INVALID_ARGUMENT);

    ctx->current_frame[ctx->current_channel_type] = frame_num;
    return SACD_OK;
}

int sacd_get_track_area_sector_range(sacd_t *ctx, channel_t area_type, uint32_t *track_area_start,
                                     uint16_t *track_area_length)
{
    if (!ctx || !track_area_start || !track_area_length ||
        (area_type != TWO_CHANNEL && area_type != MULTI_CHANNEL))
        return (SACD_INVALID_ARGUMENT);

    if (!ctx->initialized)
        return (SACD_UNINITIALIZED);

    if (area_type == MULTI_CHANNEL) {
        *track_area_start = ctx->master_toc->mc_toc_area1_start;
        *track_area_length = ctx->master_toc->mc_toc_area_length;
    } else {
        *track_area_start = ctx->master_toc->st_toc_area1_start;
        *track_area_length = ctx->master_toc->st_toc_area_length;
    }
    return SACD_OK;
}

static int read_frames(sacd_t *ctx, audio_packet_data_type_t data_type, uint32_t max_frame_size,
                       uint8_t *data, uint32_t frame_nr_start, uint32_t *frame_count,
                       uint16_t *frame_size)
{
    const bool use_current = frame_nr_start == FRAME_START_USE_CURRENT;
    uint32_t *current = &ctx->current_frame[ctx->current_channel_type];
    area_toc_t *area_toc = sacd_get_selected_area_toc(ctx);
    uint32_t requested = *frame_count;
    uint32_t total;

    *frame_count = 0;
    if (!area_toc)
        return (SACD_NOT_AVAILABLE);

    total = sacd_area_toc_get_total_play_time(area_toc);
    if (use_current) {
        frame_nr_start = *current;
        requested = SAMIN(requested, total - frame_nr_start);
    }
    if (frame_nr_start > total || requested > total - frame_nr_start)
        return (SACD_INVALID_ARGUMENT);

    for (uint32_t i = 0; i < requested; i++) {
        uint32_t length = max_frame_size;
        const int res = sacd_frame_reader_read_frame(area_toc->frame_reader, frame_nr_start + i,
                                                     data_type, data, &length);

        if (res != SACD_FRAME_READER_OK)
            return res == SACD_FRAME_READER_ERR_SOURCE_LOST ? SACD_SOURCE_LOST : SACD_IO_ERROR;

        data += length;
        if (frame_size)
            frame_size[i] = (uint16_t)length;
        *frame_count = i + 1;
        if (use_current)
            *current = frame_nr_start + i + 1;
    }

    return SACD_OK;
}

/* Get sound data */
int sacd_get_sound_data(sacd_t *ctx, uint8_t *data,
                                  uint32_t frame_nr_start, uint32_t *frame_count,
                                  uint16_t *frame_size)
{
    area_toc_t *area_toc;
    uint32_t requested;

    if (!ctx || !data || !frame_count)
        return (SACD_INVALID_ARGUMENT);

    requested = *frame_count;
    *frame_count = 0;
    if (!ctx->initialized)
        return (SACD_UNINITIALIZED);

    area_toc = sacd_get_selected_area_toc(ctx);
    if (!area_toc)
        return (SACD_NOT_AVAILABLE);

    if (area_toc->frame_format == FRAME_FORMAT_DST && !frame_size)
        return (SACD_INVALID_ARGUMENT);

    *frame_count = requested;
    return read_frames(ctx, DATA_TYPE_AUDIO,
                       (uint32_t)SACD_FRAME_SIZE_64 * sacd_area_toc_get_channel_count(area_toc) + 1,
                       data, frame_nr_start, frame_count, frame_size);
}

/* Get supplementary data */
int sacd_get_supplementary_data(sacd_t *ctx, uint8_t *data,
                                          uint32_t frame_nr_start, uint32_t *frame_count,
                                          uint16_t *frame_size)
{
    if (!ctx || !data || !frame_count || !frame_size)
        return (SACD_INVALID_ARGUMENT);

    if (!ctx->initialized) {
        *frame_count = 0;
        return (SACD_UNINITIALIZED);
    }

    return read_frames(ctx, DATA_TYPE_SUPPLEMENTARY, SACD_MAX_SUPPLEMENTARY_SIZE, data,
                       frame_nr_start, frame_count, frame_size);
}
