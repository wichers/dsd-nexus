/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief ID3v2.4 tag rendering from pipeline metadata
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


#include "dsdpipe_internal.h"

#include <libdsdpipe/metadata_tags.h>
#include <libsautil/mem.h>
#include <libsautil/sastring.h>
#include <libsautil/compat.h>

#include <id3v2/id3v2.h>
#include <id3v2/id3v2Frame.h>
#include <id3v2/id3v2Context.h>
#include <id3v2/id3v2TagIdentity.h>
#include <id3v2/id3v2Types.h>

#include <string.h>
#include <stdio.h>
#include <stdlib.h>

/*============================================================================
 * Helper Functions
 *============================================================================*/

/**
 * @brief Add a TXXX (user-defined text) frame
 */
static int add_txxx_frame(Id3v2Tag *tag, const char *description, const char *str)
{
    if (!str || !tag || !description) {
        return -1;
    }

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
    if (entry) {
        listInsertBack(entries, entry);
    }

    entry = id3v2CreateContentEntry((void *)description, strlen(description) + 1);
    if (entry) {
        listInsertBack(entries, entry);
    }

    entry = id3v2CreateContentEntry((void *)str, strlen(str) + 1);
    if (entry) {
        listInsertBack(entries, entry);
    }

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

/*============================================================================
 * Public API
 *============================================================================*/

int dsdpipe_id3_render(const dsdpipe_metadata_t *metadata,
                        uint8_t track_number,
                        uint8_t **out_data,
                        size_t *out_size)
{
    Id3v2Tag *tag = NULL;
    Id3v2TagHeader *header = NULL;
    List *frames = NULL;
    char tmp[64];
    uint8_t *serialized = NULL;
    size_t tag_size = 0;

    if (!metadata || !out_data || !out_size) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    /* Create ID3v2.4 tag structure */
    header = id3v2CreateTagHeader(ID3V2_TAG_VERSION_4, 0, 0, NULL);
    if (!header) {
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }

    frames = listCreate(id3v2PrintFrame, id3v2DeleteFrame,
                        id3v2CompareFrame, id3v2CopyFrame);
    if (!frames) {
        id3v2DestroyTagHeader(&header);
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }

    tag = id3v2CreateTag(header, frames);
    if (!tag) {
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }

    /* TIT2: Track title */
    if (metadata->track_title && metadata->track_title[0]) {
        id3v2InsertTextFrame("TIT2", ID3V2_ENCODING_UTF8, metadata->track_title, tag);
    }

    /* TALB: Album title */
    if (metadata->album_title && metadata->album_title[0]) {
        id3v2InsertTextFrame("TALB", ID3V2_ENCODING_UTF8, metadata->album_title, tag);
    }

    /* TPE1: Track artist/performer */
    if (metadata->track_performer && metadata->track_performer[0]) {
        id3v2InsertTextFrame("TPE1", ID3V2_ENCODING_UTF8, metadata->track_performer, tag);
    } else if (metadata->album_artist && metadata->album_artist[0]) {
        /* Fall back to album artist */
        id3v2InsertTextFrame("TPE1", ID3V2_ENCODING_UTF8, metadata->album_artist, tag);
    }

    /* TPE2: Album artist */
    if (metadata->album_artist && metadata->album_artist[0]) {
        id3v2InsertTextFrame("TPE2", ID3V2_ENCODING_UTF8, metadata->album_artist, tag);
    }

    /* TCOM: Composer */
    if (metadata->track_composer && metadata->track_composer[0]) {
        id3v2InsertTextFrame("TCOM", ID3V2_ENCODING_UTF8, metadata->track_composer, tag);
    }

    /* TEXT: Lyricist/Songwriter */
    if (metadata->track_songwriter && metadata->track_songwriter[0]) {
        id3v2InsertTextFrame("TEXT", ID3V2_ENCODING_UTF8, metadata->track_songwriter, tag);
    }

    /* TXXX:Arranger */
    if (metadata->track_arranger && metadata->track_arranger[0]) {
        add_txxx_frame(tag, "Arranger", metadata->track_arranger);
    }

    /* TXXX:Comment */
    if (metadata->track_message && metadata->track_message[0]) {
        add_txxx_frame(tag, "Comment", metadata->track_message);
    }

    /* TSRC: ISRC code */
    if (metadata->isrc[0]) {
        id3v2InsertTextFrame("TSRC", ID3V2_ENCODING_UTF8, metadata->isrc, tag);
    }

    /* TPUB: Publisher */
    if (metadata->album_publisher && metadata->album_publisher[0]) {
        id3v2InsertTextFrame("TPUB", ID3V2_ENCODING_UTF8, metadata->album_publisher, tag);
    }

    /* TCOP: Copyright */
    if (metadata->album_copyright && metadata->album_copyright[0]) {
        id3v2InsertTextFrame("TCOP", ID3V2_ENCODING_UTF8, metadata->album_copyright, tag);
    }

    /* TCON: Genre */
    if (metadata->genre && metadata->genre[0]) {
        id3v2InsertTextFrame("TCON", ID3V2_ENCODING_UTF8, metadata->genre, tag);
    }

    /* TDRC: Recording date (ISO 8601) */
    if (metadata->year > 0) {
        if (metadata->month > 0 && metadata->day > 0) {
            snprintf(tmp, sizeof(tmp), "%04d-%02d-%02d", metadata->year, metadata->month, metadata->day);
        } else {
            snprintf(tmp, sizeof(tmp), "%04d", metadata->year);
        }
        id3v2InsertTextFrame("TDRC", ID3V2_ENCODING_UTF8, tmp, tag);
    }

    /* TRCK: Track number/total */
    if (metadata->track_total > 0) {
        snprintf(tmp, sizeof(tmp), "%d/%d", track_number, metadata->track_total);
    } else {
        snprintf(tmp, sizeof(tmp), "%d", track_number);
    }
    id3v2InsertTextFrame("TRCK", ID3V2_ENCODING_UTF8, tmp, tag);

    /* TPOS: Disc number/total */
    if (metadata->disc_number > 0) {
        if (metadata->disc_total > 0) {
            snprintf(tmp, sizeof(tmp), "%d/%d", metadata->disc_number, metadata->disc_total);
        } else {
            snprintf(tmp, sizeof(tmp), "%d", metadata->disc_number);
        }
        id3v2InsertTextFrame("TPOS", ID3V2_ENCODING_UTF8, tmp, tag);
    }

    /* Serialize tag */
    serialized = id3v2TagSerialize(tag, &tag_size);
    if (!serialized) {
        id3v2DestroyTag(&tag);
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }

    *out_data = serialized;
    *out_size = tag_size;

    id3v2DestroyTag(&tag);
    return DSDPIPE_OK;
}
