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

#include "sacd_id3.h"

#include <libsacd/sacd.h>

#include <libsautil/mem.h>
#include <libsautil/macros.h>

#include <dsd_id3.h>

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>

#define TEXT_CHANNEL 1
#define COUNT_OF(array) (sizeof(array) / sizeof((array)[0]))

typedef struct {
    int (*get)(sacd_t *ctx, uint8_t text_channel_nr, album_text_type_t type, const char **text);
    album_text_type_t type;
} text_source_t;

/** Return the first of these texts that the disc has, or NULL. */
static const char *first_text(sacd_t *ctx, const text_source_t *sources, size_t count)
{
    for (size_t i = 0; i < count; i++) {
        const char *text = NULL;

        if (sources[i].get(ctx, TEXT_CHANNEL, sources[i].type, &text) == SACD_OK && text) {
            return text;
        }
    }
    return NULL;
}

static const char *track_text(sacd_t *ctx, uint8_t track_num, track_type_t type)
{
    const char *text = NULL;

    return sacd_get_track_text(ctx, track_num, TEXT_CHANNEL, type, &text) == SACD_OK ? text : NULL;
}

static const char *album_text(sacd_t *ctx, album_text_type_t type)
{
    const text_source_t source = {sacd_get_album_text, type};

    return first_text(ctx, &source, 1);
}

static void add_texts(sacd_t *ctx, uint8_t track_num, dsd_id3_writer_t *writer)
{
    static const text_source_t titles[] = {
        {sacd_get_album_text, ALBUM_TEXT_TYPE_TITLE},
        {sacd_get_album_text, ALBUM_TEXT_TYPE_TITLE_PHONETIC},
        {sacd_get_disc_text, ALBUM_TEXT_TYPE_TITLE},
        {sacd_get_disc_text, ALBUM_TEXT_TYPE_TITLE_PHONETIC},
    };
    static const text_source_t artists[] = {
        {sacd_get_disc_text, ALBUM_TEXT_TYPE_ARTIST},
        {sacd_get_disc_text, ALBUM_TEXT_TYPE_ARTIST_PHONETIC},
        {sacd_get_album_text, ALBUM_TEXT_TYPE_ARTIST},
        {sacd_get_album_text, ALBUM_TEXT_TYPE_ARTIST_PHONETIC},
    };
    const char *album = first_text(ctx, titles, COUNT_OF(titles));
    const char *title = track_text(ctx, track_num, TRACK_TYPE_TITLE);
    const char *performer = track_text(ctx, track_num, TRACK_TYPE_PERFORMER);

    dsd_id3_add_text(writer, "TIT2", title ? title : album);
    dsd_id3_add_text(writer, "TALB", album);
    dsd_id3_add_text(writer, "TPE1",
                     performer ? performer : first_text(ctx, artists, COUNT_OF(artists)));
    dsd_id3_add_text(writer, "TPE2", album_text(ctx, ALBUM_TEXT_TYPE_ARTIST));
    dsd_id3_add_user_text(writer, "Performer", performer);
    dsd_id3_add_text(writer, "TCOM", track_text(ctx, track_num, TRACK_TYPE_COMPOSER));
}

static void add_details(sacd_t *ctx, uint8_t track_num, dsd_id3_writer_t *writer)
{
    char text[32];
    area_isrc_t isrc = {0};
    uint16_t disc_number, disc_count, genre_index, year;
    uint8_t genre_table, month, day, track_count;

    if (sacd_get_track_isrc_num(ctx, track_num, &isrc) == SACD_OK && isrc.country_code[0]) {
        snprintf(text, sizeof(text), "%.2s%.3s%.2s%.5s", isrc.country_code, isrc.owner_code,
                 isrc.recording_year, isrc.designation_code);
        dsd_id3_add_text(writer, "TSRC", text);
    }
    dsd_id3_add_text(writer, "TPUB", album_text(ctx, ALBUM_TEXT_TYPE_PUBLISHER));
    dsd_id3_add_text(writer, "TCOP", album_text(ctx, ALBUM_TEXT_TYPE_COPYRIGHT));
    dsd_id3_add_text(writer, "TEXT", track_text(ctx, track_num, TRACK_TYPE_SONGWRITER));
    dsd_id3_add_user_text(writer, "Arranger", track_text(ctx, track_num, TRACK_TYPE_ARRANGER));
    dsd_id3_add_user_text(writer, "Comment", track_text(ctx, track_num, TRACK_TYPE_MESSAGE));
    dsd_id3_add_user_text(writer, "Extra Message",
                          track_text(ctx, track_num, TRACK_TYPE_EXTRA_MESSAGE));

    if (sacd_get_disc_sequence_num(ctx, &disc_number) == SACD_OK &&
        sacd_get_album_disc_count(ctx, &disc_count) == SACD_OK) {
        snprintf(text, sizeof(text), "%d/%d", disc_number, disc_count);
        dsd_id3_add_text(writer, "TPOS", text);
    }
    if (sacd_get_track_genre(ctx, track_num, &genre_table, &genre_index) == SACD_OK) {
        dsd_id3_add_text(writer, "TCON", sacd_genre_string(genre_table, genre_index));
    }
    if (sacd_get_disc_date(ctx, &year, &month, &day) == SACD_OK) {
        snprintf(text, sizeof(text), "%04d-%02d-%02d", year, month, day);
        dsd_id3_add_text(writer, "TDRC", text);
    }
    if (sacd_get_track_count(ctx, &track_count) == SACD_OK) {
        snprintf(text, sizeof(text), "%d/%d", track_num, track_count);
        dsd_id3_add_text(writer, "TRCK", text);
    }
}

uint8_t *sacd_id3_tag_render(sacd_t *ctx, uint8_t track_num, size_t *size)
{
    dsd_id3_writer_t writer;
    dsd_id3_begin(&writer, 4);
    add_texts(ctx, track_num, &writer);
    add_details(ctx, track_num, &writer);

    /* The writer allocates with malloc(), callers here release with sa_free() */
    uint8_t *data = dsd_id3_finish(&writer, size);
    uint8_t *copy = data ? (uint8_t *)sa_memdup(data, *size) : NULL;
    free(data);
    if (!copy) {
        *size = 0;
    }
    return copy;
}
