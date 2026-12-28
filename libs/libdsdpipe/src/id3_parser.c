/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief ID3v2 tag parser implementation using id3dev library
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


#include "id3_parser.h"
#include "dsdpipe_internal.h"

#include <libdsdpipe/dsdpipe.h>
#include <libdsdpipe/metadata_tags.h>
#include <libsautil/mem.h>
#include <libsautil/sastring.h>

/* id3dev library headers */
#include <id3v2/id3v2.h>
#include <id3v2/id3v2Frame.h>
#include <id3v2/id3v2Parser.h>
#include <id3v2/id3v2Types.h>

#include <string.h>
#include <stdlib.h>
#include <stdio.h>

/*============================================================================
 * Constants
 *============================================================================*/

/* ID3v2 header size is always 10 bytes */
#define ID3V2_HEADER_SIZE 10

/* Text beyond this is ignored: id3dev copies the rest of the tag for each frame */
#define ID3V2_MAX_TEXT_SIZE (64 * 1024)

/*============================================================================
 * Helper Functions
 *============================================================================*/

/**
 * @brief Decode syncsafe integer (ID3v2.4 size encoding)
 */
static uint32_t decode_syncsafe(const uint8_t *data)
{
    return ((uint32_t)(data[0] & 0x7F) << 21) |
           ((uint32_t)(data[1] & 0x7F) << 14) |
           ((uint32_t)(data[2] & 0x7F) << 7) |
           ((uint32_t)(data[3] & 0x7F));
}

static void encode_syncsafe(uint8_t *data, uint32_t value)
{
    data[0] = (uint8_t)((value >> 21) & 0x7F);
    data[1] = (uint8_t)((value >> 14) & 0x7F);
    data[2] = (uint8_t)((value >> 7) & 0x7F);
    data[3] = (uint8_t)(value & 0x7F);
}

static bool is_syncsafe(const uint8_t *data)
{
    return ((data[0] | data[1] | data[2] | data[3]) & 0x80) == 0;
}

static uint32_t decode_be32(const uint8_t *data)
{
    return ((uint32_t)data[0] << 24) | ((uint32_t)data[1] << 16) |
           ((uint32_t)data[2] << 8) | (uint32_t)data[3];
}

static void encode_be32(uint8_t *data, uint32_t value)
{
    data[0] = (uint8_t)(value >> 24);
    data[1] = (uint8_t)(value >> 16);
    data[2] = (uint8_t)(value >> 8);
    data[3] = (uint8_t)value;
}

/**
 * @brief Parse "N/M" format string into two numbers
 */
static void parse_track_disc(const char *str, int *number, int *total)
{
    *number = 0;
    *total = 0;

    if (!str || !str[0]) {
        return;
    }

    /* Parse first number */
    *number = atoi(str);

    /* Look for slash separator */
    const char *slash = strchr(str, '/');
    if (slash && slash[1]) {
        *total = atoi(slash + 1);
    }
}

/**
 * @brief Parse ISO 8601 date string (YYYY-MM-DD or YYYY)
 */
static void parse_date(const char *str, uint16_t *year, uint8_t *month, uint8_t *day)
{
    *year = 0;
    *month = 0;
    *day = 0;

    if (!str || strlen(str) < 4) {
        return;
    }

    /* Parse year (always first 4 chars) */
    *year = (uint16_t)atoi(str);

    /* Check for month */
    if (strlen(str) >= 7 && str[4] == '-') {
        *month = (uint8_t)atoi(str + 5);

        /* Check for day */
        if (strlen(str) >= 10 && str[7] == '-') {
            *day = (uint8_t)atoi(str + 8);
        }
    }
}

/*============================================================================
 * Validation Functions
 *============================================================================*/

static bool id3_is_valid(const uint8_t *data, size_t size)
{
    return size >= ID3V2_HEADER_SIZE && memcmp(data, "ID3", 3) == 0 &&
           data[3] >= 2 && data[3] <= 4 && is_syncsafe(data + 6);
}

bool id3_is_complete(const uint8_t *data, size_t size)
{
    return id3_is_valid(data, size) &&
           decode_syncsafe(data + 6) <= size - ID3V2_HEADER_SIZE;
}

/*============================================================================
 * Tag Sanitizing
 *
 * id3dev trusts the sizes inside a tag and does not read compressed frames or
 * frames with a data length. It gets a copy that holds only the plain text
 * frames this parser reads, with all sizes checked.
 *============================================================================*/

/**
 * @brief Undo unsynchronisation in place
 * @return New size
 */
static size_t remove_unsync(uint8_t *data, size_t size)
{
    size_t out = 0;

    for (size_t in = 0; in < size; in++) {
        data[out++] = data[in];
        if (data[in] == 0xFF && in + 1 < size && data[in + 1] == 0x00) {
            in++;
        }
    }
    return out;
}

static bool is_frame_id(const uint8_t *id, size_t length)
{
    for (size_t i = 0; i < length; i++) {
        if (!(id[i] >= 'A' && id[i] <= 'Z') && !(id[i] >= '0' && id[i] <= '9')) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Offset of the first frame behind the extended header
 */
static size_t skip_extended_header(uint8_t major, const uint8_t *body, size_t size)
{
    if (size < 4) {
        return size;
    }

    /* The v2.4 size includes itself, the v2.3 size does not */
    size_t length = (major == 4) ? decode_syncsafe(body) : (size_t)decode_be32(body) + 4;
    return (length < size) ? length : size;
}

/**
 * @brief Reduce a frame to its plain content
 *
 * @param content Frame content, modified in place
 * @param size Content size
 * @param format_flags Second flag byte of the frame header
 * @param offset Output offset of the plain content
 * @return Size of the plain content, 0 if it cannot be read
 */
static size_t plain_frame_content(uint8_t major, uint8_t *content, size_t size,
                                  uint8_t format_flags, size_t *offset)
{
    const uint8_t packed = (major == 4) ? 0x0C : 0xC0;      /* compressed, encrypted */
    const uint8_t grouped = (major == 4) ? 0x40 : 0x20;
    size_t skip = 0;

    if (format_flags & packed) {
        return 0;
    }
    if (format_flags & grouped) {
        skip += 1;
    }
    if (major == 4 && (format_flags & 0x01)) {              /* data length */
        skip += 4;
    }
    if (skip >= size) {
        return 0;
    }

    *offset = skip;
    size -= skip;
    if (major == 4 && (format_flags & 0x02)) {
        size = remove_unsync(content + skip, size);
    }
    return size;
}

/**
 * @brief Copy the readable text frames of a tag into a new, well-formed tag
 *
 * @param data Valid tag header and what follows it
 * @param size Size of data
 * @param out Output tag, free with sa_free(); NULL if there is nothing to read
 * @param out_size Output size
 * @return ID3_PARSE_OK or ID3_PARSE_ERROR_MEMORY
 */
static int sanitize_tag(const uint8_t *data, size_t size, uint8_t **out, size_t *out_size)
{
    const uint8_t major = data[3];
    const uint8_t flags = data[5];
    const size_t id_length = (major == 2) ? 3 : 4;
    const size_t header_length = (major == 2) ? 6 : 10;
    size_t body_size = decode_syncsafe(data + 6);

    *out = NULL;
    *out_size = 0;

    if (body_size > size - ID3V2_HEADER_SIZE) {
        body_size = size - ID3V2_HEADER_SIZE;
    }
    if (body_size == 0 || (major == 2 && (flags & 0x40))) {  /* v2.2: compressed tag */
        return ID3_PARSE_OK;
    }

    uint8_t *body = (uint8_t *)sa_malloc(body_size);
    uint8_t *clean = (uint8_t *)sa_malloc(ID3V2_HEADER_SIZE + ID3V2_MAX_TEXT_SIZE);
    if (!body || !clean) {
        sa_free(body);
        sa_free(clean);
        return ID3_PARSE_ERROR_MEMORY;
    }

    memcpy(body, data + ID3V2_HEADER_SIZE, body_size);
    if (major != 4 && (flags & 0x80)) {
        body_size = remove_unsync(body, body_size);
    }

    size_t pos = 0;
    size_t clean_size = 0;
    if (major != 2 && (flags & 0x40)) {
        pos = skip_extended_header(major, body, body_size);
    }

    while (body_size - pos > header_length && is_frame_id(body + pos, id_length)) {
        const uint8_t *header = body + pos;
        uint8_t *content = body + pos + header_length;
        size_t content_size;

        if (major == 2) {
            content_size = ((size_t)header[3] << 16) | ((size_t)header[4] << 8) | header[5];
        } else if (major == 3) {
            content_size = decode_be32(header + 4);
        } else if (is_syncsafe(header + 4)) {
            content_size = decode_syncsafe(header + 4);
        } else {
            break;
        }

        pos += header_length;
        if (content_size > body_size - pos) {
            break;
        }
        pos += content_size;

        /* Encoding and text, or encoding, language, description end and text */
        size_t min_size;
        if (header[0] == 'T') {
            min_size = 2;
        } else if (memcmp(header, "COMM", id_length) == 0) {
            min_size = 5;
        } else {
            continue;
        }

        size_t offset = 0;
        content_size = plain_frame_content(major, content, content_size,
                                           (major == 2) ? 0 : header[9], &offset);
        if (content_size < min_size ||
            header_length + content_size > ID3V2_MAX_TEXT_SIZE - clean_size) {
            continue;
        }

        uint8_t *frame = clean + ID3V2_HEADER_SIZE + clean_size;
        memset(frame, 0, header_length);
        memcpy(frame, header, id_length);
        if (major == 2) {
            frame[3] = (uint8_t)(content_size >> 16);
            frame[4] = (uint8_t)(content_size >> 8);
            frame[5] = (uint8_t)content_size;
        } else if (major == 3) {
            encode_be32(frame + 4, (uint32_t)content_size);
        } else {
            encode_syncsafe(frame + 4, (uint32_t)content_size);
        }
        memcpy(frame + header_length, content + offset, content_size);
        clean_size += header_length + content_size;
    }

    sa_free(body);
    if (clean_size == 0) {
        sa_free(clean);
        return ID3_PARSE_OK;
    }

    memcpy(clean, data, 5);
    clean[5] = 0;
    encode_syncsafe(clean + 6, (uint32_t)clean_size);
    *out = clean;
    *out_size = ID3V2_HEADER_SIZE + clean_size;
    return ID3_PARSE_OK;
}

/*============================================================================
 * Parser Implementation using id3dev
 *============================================================================*/

int id3_parse_to_metadata(const uint8_t *data, size_t size,
                           struct dsdpipe_metadata_s *metadata)
{
    Id3v2Tag *tag = NULL;
    char *value = NULL;
    uint8_t *clean = NULL;
    size_t clean_size = 0;

    if (!data || !metadata) {
        return ID3_PARSE_ERROR_INVALID;
    }

    if (!id3_is_valid(data, size)) {
        return ID3_PARSE_ERROR_INVALID;
    }

    int result = sanitize_tag(data, size, &clean, &clean_size);
    if (!clean) {
        return result;
    }

    tag = id3v2ParseTagFromBuffer(clean, clean_size, NULL);
    sa_free(clean);
    if (!tag) {
        return ID3_PARSE_ERROR_INVALID;
    }

    /* Create tags container if needed */
    if (!metadata->tags) {
        metadata->tags = metadata_tags_create();
        if (!metadata->tags) {
            id3v2DestroyTag(&tag);
            return ID3_PARSE_ERROR_MEMORY;
        }
    }

    /* TIT2: Track title */
    value = id3v2ReadTitle(tag);
    if (value) {
        dsdpipe_metadata_set_string(&metadata->track_title, value);
        metadata_tags_set(metadata->tags, "TIT2", value);
        free(value);
    }

    /* TPE1: Track artist/performer */
    value = id3v2ReadArtist(tag);
    if (value) {
        dsdpipe_metadata_set_string(&metadata->track_performer, value);
        metadata_tags_set(metadata->tags, "TPE1", value);
        free(value);
    }

    /* TPE2: Album artist */
    value = id3v2ReadAlbumArtist(tag);
    if (value) {
        dsdpipe_metadata_set_string(&metadata->album_artist, value);
        metadata_tags_set(metadata->tags, "TPE2", value);
        free(value);
    }

    /* TALB: Album */
    value = id3v2ReadAlbum(tag);
    if (value) {
        dsdpipe_metadata_set_string(&metadata->album_title, value);
        metadata_tags_set(metadata->tags, "TALB", value);
        free(value);
    }

    /* TCOM: Composer */
    value = id3v2ReadComposer(tag);
    if (value) {
        dsdpipe_metadata_set_string(&metadata->track_composer, value);
        metadata_tags_set(metadata->tags, "TCOM", value);
        free(value);
    }

    /* TCON: Genre */
    value = id3v2ReadGenre(tag);
    if (value) {
        dsdpipe_metadata_set_string(&metadata->genre, value);
        metadata_tags_set(metadata->tags, "TCON", value);
        free(value);
    }

    /* TRCK: Track number/total */
    value = id3v2ReadTrack(tag);
    if (value) {
        int track_num, track_total;
        parse_track_disc(value, &track_num, &track_total);
        metadata->track_number = (uint8_t)track_num;
        metadata->track_total = (uint8_t)track_total;
        metadata_tags_set(metadata->tags, "TRCK", value);
        free(value);
    }

    /* TPOS: Disc number/total */
    value = id3v2ReadDisc(tag);
    if (value) {
        int disc_num, disc_total;
        parse_track_disc(value, &disc_num, &disc_total);
        metadata->disc_number = (uint8_t)disc_num;
        metadata->disc_total = (uint8_t)disc_total;
        metadata_tags_set(metadata->tags, "TPOS", value);
        free(value);
    }

    /* TDRC or TYER: Year/Date */
    value = id3v2ReadYear(tag);
    if (!value) {
        value = id3v2ReadTextFrameContent("TDRC", tag);
    }
    if (value) {
        parse_date(value, &metadata->year, &metadata->month, &metadata->day);
        metadata_tags_set(metadata->tags, "TDRC", value);
        free(value);
    }

    /* TSRC: ISRC */
    value = id3v2ReadTextFrameContent("TSRC", tag);
    if (value) {
        size_t len = strlen(value);
        if (len < sizeof(metadata->isrc)) {
            sa_strlcpy(metadata->isrc, value, sizeof(metadata->isrc));
        }
        metadata_tags_set(metadata->tags, "TSRC", value);
        free(value);
    }

    /* TPUB: Publisher */
    value = id3v2ReadTextFrameContent("TPUB", tag);
    if (value) {
        dsdpipe_metadata_set_string(&metadata->album_publisher, value);
        metadata_tags_set(metadata->tags, "TPUB", value);
        free(value);
    }

    /* TCOP: Copyright */
    value = id3v2ReadTextFrameContent("TCOP", tag);
    if (value) {
        dsdpipe_metadata_set_string(&metadata->album_copyright, value);
        metadata_tags_set(metadata->tags, "TCOP", value);
        free(value);
    }

    /* TEXT: Lyricist/Songwriter */
    value = id3v2ReadTextFrameContent("TEXT", tag);
    if (value) {
        dsdpipe_metadata_set_string(&metadata->track_songwriter, value);
        metadata_tags_set(metadata->tags, "TEXT", value);
        free(value);
    }

    /* COMM: Comment -> track_message */
    value = id3v2ReadComment(tag);
    if (value) {
        dsdpipe_metadata_set_string(&metadata->track_message, value);
        metadata_tags_set(metadata->tags, "COMM", value);
        free(value);
    }

    /* Now iterate all frames to capture any we missed */
    ListIter traverser = id3v2CreateFrameTraverser(tag);
    Id3v2Frame *frame;
    char frame_id[ID3V2_FRAME_ID_MAX_SIZE + 1];

    while ((frame = id3v2FrameTraverse(&traverser)) != NULL) {
        if (!frame->header) {
            continue;
        }

        memset(frame_id, 0, sizeof(frame_id));
        memcpy(frame_id, frame->header->id, ID3V2_FRAME_ID_MAX_SIZE);

        /* Skip if already in tags */
        if (metadata_tags_has(metadata->tags, frame_id)) {
            continue;
        }

        /* Handle text frames we haven't processed */
        if (frame_id[0] == 'T' && strcmp(frame_id, "TXXX") != 0) {
            value = id3v2ReadTextFrameContent(frame_id, tag);
            if (value && value[0]) {
                metadata_tags_set(metadata->tags, frame_id, value);
            }
            free(value);
        }
        /* Handle TXXX frames */
        else if (strcmp(frame_id, "TXXX") == 0) {
            ListIter entryIter = id3v2CreateFrameEntryTraverser(frame);
            size_t dataSize = 0;

            /* Skip encoding byte */
            free(id3v2ReadFrameEntry(&entryIter, &dataSize));

            /* Get description */
            char *description = id3v2ReadFrameEntryAsChar(&entryIter, &dataSize);

            /* Get value */
            char *txxx_value = id3v2ReadFrameEntryAsChar(&entryIter, &dataSize);

            if (description && txxx_value) {
                char key[256];
                snprintf(key, sizeof(key), "TXXX:%s", description);

                /* Map specific TXXX to metadata fields */
                if (strcmp(description, "Arranger") == 0) {
                    dsdpipe_metadata_set_string(&metadata->track_arranger, txxx_value);
                }

                metadata_tags_set(metadata->tags, key, txxx_value);
            }

            if (description) free(description);
            if (txxx_value) free(txxx_value);
        }
    }

    /* Clean up */
    id3v2DestroyTag(&tag);

    return result;
}
