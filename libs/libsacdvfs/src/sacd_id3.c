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

#include <id3v2/id3v2.h>
#include <id3v2/id3v2Frame.h>
#include <id3v2/id3v2Context.h>
#include <id3v2/id3v2TagIdentity.h>
#include <id3v2/id3v2Types.h>

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>

#define TEXT_CHANNEL 1
#define COUNT_OF(array) (sizeof(array) / sizeof((array)[0]))

/**
 * Helper function to add a custom TXXX frame (user-defined text)
 */
static int add_txxx_frame(Id3v2Tag *tag, const char *description, const char *str)
{
    if (!str || !tag || !description)
        return -1;

    List *context = id3v2CreateUserDefinedTextFrameContext();
    if (!context) {
        return -1;
    }

    List *entries = listCreate(id3v2PrintContentEntry, id3v2DeleteContentEntry,
                               id3v2CompareContentEntry, id3v2CopyContentEntry);
    if (!entries) {
        listFree(context);
        return -1;
    }

    /* Add encoding byte (UTF-8 = 0x03) */
    Id3v2ContentEntry *entry = id3v2CreateContentEntry((void *)"\x03", 1);
    if (entry) listInsertBack(entries, entry);

    entry = id3v2CreateContentEntry((void *)description, strlen(description) + 1);
    if (entry) listInsertBack(entries, entry);

    entry = id3v2CreateContentEntry((void *)str, strlen(str) + 1);
    if (entry) listInsertBack(entries, entry);

    /* Create frame header */
    Id3v2FrameHeader *frameHeader = id3v2CreateFrameHeader(
        (uint8_t *)"TXXX", 0, 0, 0, 0, 0, 0, 0);

    if (!frameHeader) {
        listFree(entries);
        listFree(context);
        return -1;
    }

    /* Create and attach frame */
    Id3v2Frame *frame = id3v2CreateFrame(frameHeader, context, entries);
    if (!frame) {
        return -1;
    }

    return id3v2AttachFrameToTag(tag, frame);
}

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

static void add_text(Id3v2Tag *tag, const char *id, const char *text)
{
    if (text) {
        id3v2InsertTextFrame(id, ID3V2_ENCODING_UTF8, text, tag);
    }
}

static void add_texts(sacd_t *ctx, uint8_t track_num, Id3v2Tag *tag)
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

    add_text(tag, "TIT2", title ? title : album);
    add_text(tag, "TALB", album);
    add_text(tag, "TPE1",
             performer ? performer : first_text(ctx, artists, COUNT_OF(artists)));
    add_text(tag, "TPE2", album_text(ctx, ALBUM_TEXT_TYPE_ARTIST));
    add_txxx_frame(tag, "Performer", performer);
    add_text(tag, "TCOM", track_text(ctx, track_num, TRACK_TYPE_COMPOSER));
}

static void add_details(sacd_t *ctx, uint8_t track_num, Id3v2Tag *tag)
{
    char text[32];
    area_isrc_t isrc = {0};
    uint16_t disc_number, disc_count, genre_index, year;
    uint8_t genre_table, month, day, track_count;

    if (sacd_get_track_isrc_num(ctx, track_num, &isrc) == SACD_OK && isrc.country_code[0]) {
        snprintf(text, sizeof(text), "%.2s%.3s%.2s%.5s", isrc.country_code, isrc.owner_code,
                 isrc.recording_year, isrc.designation_code);
        add_text(tag, "TSRC", text);
    }
    add_text(tag, "TPUB", album_text(ctx, ALBUM_TEXT_TYPE_PUBLISHER));
    add_text(tag, "TCOP", album_text(ctx, ALBUM_TEXT_TYPE_COPYRIGHT));
    add_text(tag, "TEXT", track_text(ctx, track_num, TRACK_TYPE_SONGWRITER));
    add_txxx_frame(tag, "Arranger", track_text(ctx, track_num, TRACK_TYPE_ARRANGER));
    add_txxx_frame(tag, "Comment", track_text(ctx, track_num, TRACK_TYPE_MESSAGE));
    add_txxx_frame(tag, "Extra Message", track_text(ctx, track_num, TRACK_TYPE_EXTRA_MESSAGE));

    if (sacd_get_disc_sequence_num(ctx, &disc_number) == SACD_OK &&
        sacd_get_album_disc_count(ctx, &disc_count) == SACD_OK) {
        snprintf(text, sizeof(text), "%d/%d", disc_number, disc_count);
        add_text(tag, "TPOS", text);
    }
    if (sacd_get_track_genre(ctx, track_num, &genre_table, &genre_index) == SACD_OK) {
        add_text(tag, "TCON", sacd_genre_string(genre_table, genre_index));
    }
    if (sacd_get_disc_date(ctx, &year, &month, &day) == SACD_OK) {
        snprintf(text, sizeof(text), "%04d-%02d-%02d", year, month, day);
        add_text(tag, "TDRC", text);
    }
    if (sacd_get_track_count(ctx, &track_count) == SACD_OK) {
        snprintf(text, sizeof(text), "%d/%d", track_num, track_count);
        add_text(tag, "TRCK", text);
    }
}

uint8_t *sacd_id3_tag_render(sacd_t *ctx, uint8_t track_num, size_t *size)
{
    Id3v2TagHeader *header = id3v2CreateTagHeader(ID3V2_TAG_VERSION_4, 0, 0, NULL);
    List *frames = listCreate(id3v2PrintFrame, id3v2DeleteFrame, id3v2CompareFrame,
                              id3v2CopyFrame);
    Id3v2Tag *tag = header && frames ? id3v2CreateTag(header, frames) : NULL;
    uint8_t *serialized;
    uint8_t *copy = NULL;

    *size = 0;
    if (!tag) {
        id3v2DestroyTagHeader(&header);
        if (frames) {
            listFree(frames);
        }
        return NULL;
    }
    add_texts(ctx, track_num, tag);
    add_details(ctx, track_num, tag);

    /* id3dev allocates with malloc(), callers here release with sa_free() */
    serialized = id3v2TagSerialize(tag, size);
    if (serialized) {
        copy = (uint8_t *)sa_memdup(serialized, *size);
        free(serialized);
    }
    id3v2DestroyTag(&tag);
    return copy;
}
