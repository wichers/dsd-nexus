/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Names for folders and files, and descriptions of an area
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

#include <libsautil/mem.h>
#include <libsautil/sa_path.h>
#include <libsautil/sastring.h>

#include <stdio.h>

#define ARTIST_SIZE 61
#define TITLE_SIZE 121

typedef int (*text_getter_t)(sacd_t *ctx, uint8_t text_channel_nr, album_text_type_t type,
                             const char **text);

/** Text of the disc or the album, whichever comes first and has one; NULL if neither does. */
static const char *get_text(sacd_t *ctx, uint8_t text_channel, album_text_type_t type,
                            text_getter_t first, text_getter_t second)
{
    const char *text = NULL;

    if (first(ctx, text_channel, type, &text) == SACD_OK && text) {
        return text;
    }
    text = NULL;
    return second(ctx, text_channel, type, &text) == SACD_OK ? text : NULL;
}

static const char *get_artist(sacd_t *ctx, uint8_t text_channel)
{
    return get_text(ctx, text_channel, ALBUM_TEXT_TYPE_ARTIST, sacd_get_disc_text,
                    sacd_get_album_text);
}

static void clean_title(char *title, const char *text)
{
    title[0] = '\0';
    if (text) {
        sa_utf8_strlcpy(title, text, TITLE_SIZE);
        sa_sanitize_filename(title, TITLE_SIZE);
    }
}

/** Takes only the first name of a list. */
static void clean_artist(char *artist, const char *text)
{
    artist[0] = '\0';
    if (text) {
        sa_extract_first_token(artist, text, ARTIST_SIZE, NULL);
        sa_sanitize_filename(artist, ARTIST_SIZE);
    }
}

/** Name without the disc number. Sets the numbers, disc_count is 1 for a single disc. */
static char *get_album_name(sacd_t *ctx, sacd_path_format_t format, uint8_t text_channel,
                            uint16_t *disc_number, uint16_t *disc_count)
{
    char title[TITLE_SIZE], artist[ARTIST_SIZE];
    uint16_t year = 0;
    uint8_t month, day;

    if (sacd_get_album_disc_count(ctx, disc_count) != SACD_OK ||
        sacd_get_disc_sequence_num(ctx, disc_number) != SACD_OK) {
        return NULL;
    }
    /* Discs of one album can have their own titles, but share its folder */
    clean_title(title, *disc_count > 1
                           ? get_text(ctx, text_channel, ALBUM_TEXT_TYPE_TITLE,
                                      sacd_get_album_text, sacd_get_disc_text)
                           : get_text(ctx, text_channel, ALBUM_TEXT_TYPE_TITLE,
                                      sacd_get_disc_text, sacd_get_album_text));
    clean_artist(artist, format != SACD_PATH_TITLE_ONLY ? get_artist(ctx, text_channel) : NULL);
    if (format == SACD_PATH_YEAR_ARTIST_TITLE) {
        sacd_get_disc_date(ctx, &year, &month, &day);
    }

    if (artist[0] && title[0]) {
        return year > 0 ? sa_asprintf("%04u - %s - %s", year, artist, title)
                        : sa_asprintf("%s - %s", artist, title);
    }
    return sa_strdup(title[0] ? title : artist[0] ? artist : "Unknown Album");
}

char *sacd_get_album_dir(sacd_t *ctx, sacd_path_format_t format, uint8_t text_channel)
{
    uint16_t number, count;
    char *name = get_album_name(ctx, format, text_channel, &number, &count);
    char *result;

    if (!name || count <= 1) {
        return name;
    }
    result = sa_asprintf("%s (Disc %u of %u)", name, number, count);
    sa_free(name);
    return result;
}

char *sacd_get_album_path(sacd_t *ctx, sacd_path_format_t format, uint8_t text_channel)
{
    uint16_t number, count;
    char *name = get_album_name(ctx, format, text_channel, &number, &count);
    char *result;

    if (!name || count <= 1) {
        return name;
    }
    result = sa_asprintf("%s/Disc %u", name, number);
    sa_free(name);
    return result;
}

char *sacd_get_track_filename(sacd_t *ctx, uint8_t track_num, sacd_track_format_t format,
                              uint8_t text_channel)
{
    char title[TITLE_SIZE], artist[ARTIST_SIZE];
    const char *text = NULL;
    uint8_t count;

    if (sacd_get_track_count(ctx, &count) != SACD_OK || track_num < 1 || track_num > count) {
        return NULL;
    }
    if (format == SACD_TRACK_NUM_ONLY) {
        return sa_asprintf("%02u", track_num);
    }

    sacd_get_track_text(ctx, track_num, text_channel, TRACK_TYPE_TITLE, &text);
    clean_title(title, text);
    artist[0] = '\0';
    if (format == SACD_TRACK_NUM_ARTIST_TITLE) {
        text = NULL;
        sacd_get_track_text(ctx, track_num, text_channel, TRACK_TYPE_PERFORMER, &text);
        clean_artist(artist, text ? text : get_artist(ctx, text_channel));
    }

    if (artist[0] && title[0]) {
        return sa_asprintf("%02u - %s - %s", track_num, artist, title);
    }
    if (artist[0] || title[0]) {
        return sa_asprintf("%02u - %s", track_num, title[0] ? title : artist);
    }
    return sa_asprintf("%02u - Track %u", track_num, track_num);
}

const char *sacd_get_speaker_config_string(sacd_t *ctx)
{
    uint8_t config, usage;
    uint16_t channels;

    if (sacd_get_area_channel_count(ctx, &channels) == SACD_OK &&
        sacd_get_area_loudspeaker_config(ctx, &config, &usage) == SACD_OK) {
        if (channels == 2 && config == 0) {
            return "2.0 Stereo";
        }
        if (channels == 5 && config == 3) {
            return "5.0 Surround";
        }
        if (channels == 6 && config == 4) {
            return "5.1 Surround";
        }
    }
    return "Unknown";
}

const char *sacd_get_frame_format_string(sacd_t *ctx)
{
    frame_format_t format;

    if (sacd_get_area_frame_format_enum(ctx, &format) == SACD_OK) {
        switch (format) {
        case FRAME_FORMAT_DST: return "DST";
        case FRAME_FORMAT_DSD_3_IN_14: return "DSD (3-in-14)";
        case FRAME_FORMAT_DSD_3_IN_16: return "DSD (3-in-16)";
        default: break;
        }
    }
    return "Unknown";
}
