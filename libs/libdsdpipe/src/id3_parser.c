/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief ID3v2 tag parser implementation using id3v2lib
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
#include <libsautil/log.h>
#include <libsautil/mem.h>
#include <libsautil/sastring.h>

#include <id3v2lib.h>

#include <string.h>
#include <stdlib.h>
#include <stdio.h>

/*============================================================================
 * Constants
 *============================================================================*/

/* Size of a tag header, and of a frame header since ID3v2.3 */
#define ID3V2_HEADER_SIZE 10

/* Text beyond this is ignored */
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
 * id3v2lib reads plain ID3v2.3 and v2.4 frames only: no v2.2, unsynchronisation,
 * compression or data length. It gets an ID3v2.3 copy that holds only the text
 * frames this parser reads. Pictures are read directly.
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
 * @brief ID3v2.3 name of an ID3v2.2 text or comment frame, NULL if it has none
 */
static const char *frame_id_from_v22(const uint8_t *id)
{
    static const char names[][2][5] = {
        {"COM", "COMM"}, {"TAL", "TALB"}, {"TBP", "TBPM"}, {"TCM", "TCOM"}, {"TCO", "TCON"},
        {"TCP", "TCMP"}, {"TCR", "TCOP"}, {"TDA", "TDAT"}, {"TDY", "TDLY"}, {"TEN", "TENC"},
        {"TFT", "TFLT"}, {"TIM", "TIME"}, {"TKE", "TKEY"}, {"TLA", "TLAN"}, {"TLE", "TLEN"},
        {"TMT", "TMED"}, {"TOA", "TOPE"}, {"TOF", "TOFN"}, {"TOL", "TOLY"}, {"TOR", "TORY"},
        {"TOT", "TOAL"}, {"TP1", "TPE1"}, {"TP2", "TPE2"}, {"TP3", "TPE3"}, {"TP4", "TPE4"},
        {"TPA", "TPOS"}, {"TPB", "TPUB"}, {"TRC", "TSRC"}, {"TRD", "TRDA"}, {"TRK", "TRCK"},
        {"TSI", "TSIZ"}, {"TSS", "TSSE"}, {"TT1", "TIT1"}, {"TT2", "TIT2"}, {"TT3", "TIT3"},
        {"TXT", "TEXT"}, {"TXX", "TXXX"}, {"TYE", "TYER"},
    };

    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        if (memcmp(names[i][0], id, 3) == 0) {
            return names[i][1];
        }
    }
    return NULL;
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

/** Text that every output format accepts as a MIME type of a picture */
static bool is_picture_mime_type(const char *text)
{
    const size_t length = strlen(text);

    for (size_t i = 0; i < length; i++) {
        if (text[i] <= ' ' || text[i] > '~') {
            return false;
        }
    }
    return length <= 64 && strncmp(text, "image/", 6) == 0;
}

/** Which picture of a tag has been chosen */
typedef enum { PICTURE_NONE, PICTURE_ANY, PICTURE_FRONT_COVER } picture_choice_t;

/**
 * @brief Use the picture of an APIC frame, or PIC in ID3v2.2, if it is a better choice
 * @return ID3_PARSE_OK, also for a frame that cannot be used, or ID3_PARSE_ERROR_MEMORY
 */
static int read_picture(uint8_t major, const uint8_t *content, size_t size,
                        dsdpipe_metadata_t *metadata, picture_choice_t *choice)
{
    enum { FRONT_COVER = 3 };
    const uint8_t encoding = content[0];
    const size_t unit = (encoding == ID3v2_ENCODING_UNICODE ||
                         encoding == ID3v2_ENCODING_UTF16_BE) ? 2 : 1;
    const char *format = (const char *)content + 1;
    size_t pos;

    if (major == 2) {
        pos = 1 + 3;                                    /* such as "JPG" */
    } else {
        const uint8_t *end = (const uint8_t *)memchr(content + 1, 0, size - 1);
        pos = end ? (size_t)(end - content) + 1 : size;
    }
    if (pos >= size || strncmp(format, "-->", 3) == 0) {    /* a link */
        return ID3_PARSE_OK;
    }

    const picture_choice_t found =
        (content[pos++] == FRONT_COVER) ? PICTURE_FRONT_COVER : PICTURE_ANY;
    while (pos + unit <= size && (content[pos] != 0 || content[pos + unit - 1] != 0)) {
        pos += unit;                                    /* description */
    }
    pos += unit;
    if (found <= *choice || pos >= size) {
        return ID3_PARSE_OK;
    }
    if (size - pos > DSDPIPE_MAX_PICTURE_SIZE) {
        sa_log(NULL, SA_LOG_WARNING, "The picture in the tag is too large and is left out\n");
        return ID3_PARSE_OK;
    }

    /* Tags often name the wrong type */
    const char *mime_type = dsdpipe_picture_type(content + pos, size - pos);
    if (!mime_type) {
        mime_type = (major != 2 && is_picture_mime_type(format)) ? format : "image/";
    }
    if (dsdpipe_metadata_set_picture(metadata, mime_type, content + pos, size - pos) !=
        DSDPIPE_OK) {
        return ID3_PARSE_ERROR_MEMORY;
    }
    *choice = found;
    return ID3_PARSE_OK;
}

/**
 * @brief Copy the readable text frames of a tag into a new, well-formed ID3v2.3 tag
 *
 * @param data Valid tag header and what follows it
 * @param size Size of data
 * @param metadata Receives the picture of the tag
 * @param out Output tag, free with sa_free(); NULL if there is no text to read
 * @param out_size Output size
 * @return ID3_PARSE_OK or ID3_PARSE_ERROR_MEMORY
 */
static int sanitize_tag(const uint8_t *data, size_t size, dsdpipe_metadata_t *metadata,
                        uint8_t **out, size_t *out_size)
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

    picture_choice_t picture = PICTURE_NONE;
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
        const bool is_picture = memcmp(header, (major == 2) ? "PIC" : "APIC", id_length) == 0;
        size_t min_size;
        if (header[0] == 'T') {
            min_size = 2;
        } else if (is_picture || memcmp(header, "COMM", id_length) == 0) {
            min_size = 5;
        } else {
            continue;
        }

        size_t offset = 0;
        content_size = plain_frame_content(major, content, content_size,
                                           (major == 2) ? 0 : header[9], &offset);
        if (is_picture) {
            if (content_size >= min_size &&
                read_picture(major, content + offset, content_size, metadata, &picture) !=
                    ID3_PARSE_OK) {
                sa_free(body);
                sa_free(clean);
                return ID3_PARSE_ERROR_MEMORY;
            }
            continue;
        }
        const char *id = (major == 2) ? frame_id_from_v22(header) : (const char *)header;
        if (!id || content_size < min_size ||
            ID3V2_HEADER_SIZE + content_size > ID3V2_MAX_TEXT_SIZE - clean_size) {
            continue;
        }

        uint8_t *frame = clean + ID3V2_HEADER_SIZE + clean_size;
        memset(frame, 0, ID3V2_HEADER_SIZE);
        memcpy(frame, id, 4);
        encode_be32(frame + 4, (uint32_t)content_size);
        memcpy(frame + ID3V2_HEADER_SIZE, content + offset, content_size);
        clean_size += ID3V2_HEADER_SIZE + content_size;
    }

    sa_free(body);
    if (clean_size == 0) {
        sa_free(clean);
        return ID3_PARSE_OK;
    }

    memcpy(clean, "ID3\3\0\0", 6);
    encode_syncsafe(clean + 6, (uint32_t)clean_size);
    *out = clean;
    *out_size = ID3V2_HEADER_SIZE + clean_size;
    return ID3_PARSE_OK;
}

/*============================================================================
 * Text Decoding
 *============================================================================*/

/** Strings of a frame, one after another with a terminator in between */
typedef struct {
    const uint8_t *data;
    size_t size;
    bool utf16;
    bool big_endian;
} strings_t;

static bool has_byte_order_mark(const uint8_t *data, size_t size)
{
    return size >= 2 && ((data[0] == 0xFF && data[1] == 0xFE) ||
                         (data[0] == 0xFE && data[1] == 0xFF));
}

static strings_t strings_open(const char *text, int size, char encoding)
{
    strings_t strings = {.data = (const uint8_t *)text, .size = (size_t)size};

    /* Some programs write UTF-16 without announcing it */
    strings.utf16 = encoding == ID3v2_ENCODING_UNICODE || encoding == ID3v2_ENCODING_UTF16_BE ||
                    has_byte_order_mark(strings.data, strings.size);
    strings.big_endian = encoding == ID3v2_ENCODING_UTF16_BE;
    return strings;
}

static char *put_utf8(char *out, uint32_t code)
{
    if (code < 0x80) {
        *out++ = (char)code;
    } else if (code < 0x800) {
        *out++ = (char)(0xC0 | (code >> 6));
        *out++ = (char)(0x80 | (code & 0x3F));
    } else if (code < 0x10000) {
        *out++ = (char)(0xE0 | (code >> 12));
        *out++ = (char)(0x80 | ((code >> 6) & 0x3F));
        *out++ = (char)(0x80 | (code & 0x3F));
    } else {
        *out++ = (char)(0xF0 | (code >> 18));
        *out++ = (char)(0x80 | ((code >> 12) & 0x3F));
        *out++ = (char)(0x80 | ((code >> 6) & 0x3F));
        *out++ = (char)(0x80 | (code & 0x3F));
    }
    return out;
}

static uint32_t utf16_unit(const strings_t *strings, size_t index)
{
    const uint8_t *unit = strings->data + 2 * index;

    return strings->big_endian ? ((uint32_t)unit[0] << 8) | unit[1]
                               : ((uint32_t)unit[1] << 8) | unit[0];
}

static char *next_utf16_string(strings_t *strings)
{
    if (has_byte_order_mark(strings->data, strings->size)) {
        strings->big_endian = strings->data[0] == 0xFE;
        strings->data += 2;
        strings->size -= 2;
    }

    const size_t available = strings->size / 2;
    size_t count = 0;
    while (count < available && utf16_unit(strings, count) != 0) {
        count++;
    }

    char *result = (char *)sa_malloc(count * 3 + 1);
    char *out = result;
    for (size_t i = 0; result && i < count; i++) {
        uint32_t code = utf16_unit(strings, i);

        if (code >= 0xD800 && code < 0xE000) {
            const uint32_t low = (i + 1 < count) ? utf16_unit(strings, i + 1) : 0;

            if (code < 0xDC00 && low >= 0xDC00 && low < 0xE000) {
                code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
                i++;
            } else {
                code = 0xFFFD;      /* half of a character */
            }
        }
        out = put_utf8(out, code);
    }
    if (result) {
        *out = '\0';
    }

    const size_t used = (count < available) ? 2 * (count + 1) : strings->size;
    strings->data += used;
    strings->size -= used;
    return result;
}

static bool is_utf8(const uint8_t *data, size_t size)
{
    const uint8_t *end = data + size;

    while (data < end) {
        int32_t code;
        if (sa_utf8_decode(&code, &data, end, 0) < 0) {
            return false;
        }
    }
    return true;
}

/** UTF-8 and ISO-8859-1. Tags often name the wrong one of the two, so the text decides. */
static char *next_byte_string(strings_t *strings)
{
    const uint8_t *data = strings->data;
    const uint8_t *end = (const uint8_t *)memchr(data, 0, strings->size);
    const size_t length = end ? (size_t)(end - data) : strings->size;
    char *result = (char *)sa_malloc(length * 2 + 1);

    if (result && is_utf8(data, length)) {
        const size_t mark = (length >= 3 && memcmp(data, "\xEF\xBB\xBF", 3) == 0) ? 3 : 0;
        memcpy(result, data + mark, length - mark);
        result[length - mark] = '\0';
    } else if (result) {
        char *out = result;
        for (size_t i = 0; i < length; i++) {
            out = put_utf8(out, data[i]);
        }
        *out = '\0';
    }

    const size_t used = end ? length + 1 : length;
    strings->data += used;
    strings->size -= used;
    return result;
}

/**
 * @brief Next string of a frame as UTF-8
 * @param string Free with sa_free(); NULL if there are no more strings
 * @return ID3_PARSE_OK or ID3_PARSE_ERROR_MEMORY
 */
static int next_string(strings_t *strings, char **string)
{
    *string = NULL;
    if (strings->size == 0) {
        return ID3_PARSE_OK;
    }
    *string = strings->utf16 ? next_utf16_string(strings) : next_byte_string(strings);
    return *string ? ID3_PARSE_OK : ID3_PARSE_ERROR_MEMORY;
}

static strings_t text_frame_strings(const ID3v2_Frame *frame)
{
    const ID3v2_TextFrameData *data = ((const ID3v2_TextFrame *)frame)->data;

    return strings_open(data->text, data->size, data->encoding);
}

/**
 * @brief Text of the first frame with this id
 * @param text Free with sa_free(); NULL if there is no such frame
 * @return ID3_PARSE_OK or ID3_PARSE_ERROR_MEMORY
 */
static int read_text(ID3v2_Tag *tag, const char *id, char **text)
{
    const ID3v2_Frame *frame = ID3v2_Tag_get_frame(tag, id);
    strings_t strings = {0};

    if (frame && strcmp(id, "COMM") == 0) {
        const ID3v2_CommentFrameData *data = ((const ID3v2_CommentFrame *)frame)->data;
        strings = strings_open(data->comment, data->size, data->encoding);
    } else if (frame) {
        strings = text_frame_strings(frame);
    }
    return next_string(&strings, text);
}

/*============================================================================
 * Parser Implementation
 *============================================================================*/

static int store_tag(dsdpipe_metadata_t *metadata, const char *key, const char *value)
{
    return metadata_tags_set(metadata->tags, key, value) == 0 ? ID3_PARSE_OK
                                                              : ID3_PARSE_ERROR_MEMORY;
}

static int store_field(char **field, const char *value)
{
    return dsdpipe_metadata_set_string(field, value) == DSDPIPE_OK ? ID3_PARSE_OK
                                                                   : ID3_PARSE_ERROR_MEMORY;
}

/** Frames that belong to one text of the metadata */
static int read_texts(ID3v2_Tag *tag, dsdpipe_metadata_t *metadata)
{
    const struct {
        const char *id;
        char **field;
    } texts[] = {
        {"TIT2", &metadata->track_title},
        {"TPE1", &metadata->track_performer},
        {"TPE2", &metadata->album_artist},
        {"TALB", &metadata->album_title},
        {"TCOM", &metadata->track_composer},
        {"TCON", &metadata->genre},
        {"TPUB", &metadata->album_publisher},
        {"TCOP", &metadata->album_copyright},
        {"TEXT", &metadata->track_songwriter},
        {"COMM", &metadata->track_message},
    };
    int result = ID3_PARSE_OK;

    for (size_t i = 0; result == ID3_PARSE_OK && i < sizeof(texts) / sizeof(texts[0]); i++) {
        char *value;

        result = read_text(tag, texts[i].id, &value);
        if (value) {
            result = store_field(texts[i].field, value);
            if (result == ID3_PARSE_OK) {
                result = store_tag(metadata, texts[i].id, value);
            }
            sa_free(value);
        }
    }
    return result;
}

static void store_track(dsdpipe_metadata_t *metadata, const char *value)
{
    int number, total;

    parse_track_disc(value, &number, &total);
    metadata->track_number = (uint8_t)number;
    metadata->track_total = (uint8_t)total;
}

static void store_disc(dsdpipe_metadata_t *metadata, const char *value)
{
    int number, total;

    parse_track_disc(value, &number, &total);
    metadata->disc_number = (uint8_t)number;
    metadata->disc_total = (uint8_t)total;
}

static void store_date(dsdpipe_metadata_t *metadata, const char *value)
{
    parse_date(value, &metadata->year, &metadata->month, &metadata->day);
}

/** Day and month of an ID3v2.3 tag, as DDMM */
static void store_day(dsdpipe_metadata_t *metadata, const char *value)
{
    int day, month;

    if (strlen(value) == 4 && sscanf(value, "%2d%2d", &day, &month) == 2 && day >= 1 &&
        day <= 31 && month >= 1 && month <= 12) {
        metadata->day = (uint8_t)day;
        metadata->month = (uint8_t)month;
    }
}

static void store_isrc(dsdpipe_metadata_t *metadata, const char *value)
{
    if (strlen(value) < sizeof(metadata->isrc)) {
        sa_strlcpy(metadata->isrc, value, sizeof(metadata->isrc));
    }
}

/** Frames whose text is converted */
static int read_numbers(ID3v2_Tag *tag, dsdpipe_metadata_t *metadata)
{
    static const struct {
        const char *id;
        const char *key;
        void (*store)(dsdpipe_metadata_t *metadata, const char *value);
    } numbers[] = {
        {"TRCK", "TRCK", store_track},
        {"TPOS", "TPOS", store_disc},
        {"TDRC", "TDRC", store_date},
        {"TYER", "TDRC", store_date},       /* replaces TDRC if a tag has both */
        {"TDAT", "TDAT", store_day},        /* belongs to TYER */
        {"TSRC", "TSRC", store_isrc},
    };
    int result = ID3_PARSE_OK;

    for (size_t i = 0; result == ID3_PARSE_OK && i < sizeof(numbers) / sizeof(numbers[0]); i++) {
        char *value;

        result = read_text(tag, numbers[i].id, &value);
        if (value) {
            numbers[i].store(metadata, value);
            result = store_tag(metadata, numbers[i].key, value);
            sa_free(value);
        }
    }
    return result;
}

static int read_user_text(ID3v2_Tag *tag, strings_t *strings, dsdpipe_metadata_t *metadata)
{
    char *description, *value = NULL;
    int result = next_string(strings, &description);

    if (description) {
        result = next_string(strings, &value);
    }
    if (value) {
        char key[256];
        snprintf(key, sizeof(key), "TXXX:%s", description);

        /* Map specific TXXX to metadata fields */
        if (strcmp(description, "Arranger") == 0) {
            result = store_field(&metadata->track_arranger, value);
        } else if (strcmp(description, "Comment") == 0 && !ID3v2_Tag_get_frame(tag, "COMM")) {
            result = store_field(&metadata->track_message, value);
        }
        if (result == ID3_PARSE_OK) {
            result = store_tag(metadata, key, value);
        }
    }
    sa_free(description);
    sa_free(value);
    return result;
}

/** Text frames that have no field of their own */
static int read_other_frames(ID3v2_Tag *tag, dsdpipe_metadata_t *metadata)
{
    int result = ID3_PARSE_OK;

    for (const ID3v2_FrameList *node = tag->frames;
         result == ID3_PARSE_OK && node && node->frame; node = node->next) {
        const ID3v2_Frame *frame = node->frame;
        char id[ID3v2_FRAME_HEADER_ID_LENGTH + 1] = {0};

        memcpy(id, frame->header->id, ID3v2_FRAME_HEADER_ID_LENGTH);
        const bool is_user_text = strcmp(id, "TXXX") == 0;
        if (id[0] != 'T' || (!is_user_text && ID3v2_Tag_get_frame(tag, id) != frame)) {
            continue;
        }

        strings_t strings = text_frame_strings(frame);
        if (is_user_text) {
            result = read_user_text(tag, &strings, metadata);
        } else {
            char *value;

            result = next_string(&strings, &value);
            if (value && value[0]) {
                result = store_tag(metadata, id, value);
            }
            sa_free(value);
        }
    }
    return result;
}

int id3_parse_to_metadata(const uint8_t *data, size_t size,
                           struct dsdpipe_metadata_s *metadata)
{
    uint8_t *clean = NULL;
    size_t clean_size = 0;

    if (!data || !metadata) {
        return ID3_PARSE_ERROR_INVALID;
    }

    if (!id3_is_valid(data, size)) {
        return ID3_PARSE_ERROR_INVALID;
    }

    int result = sanitize_tag(data, size, metadata, &clean, &clean_size);
    if (!clean) {
        return result;
    }

    ID3v2_Tag *tag = ID3v2_read_tag_from_buffer((const char *)clean, (int)clean_size);
    sa_free(clean);
    if (!tag) {
        return ID3_PARSE_ERROR_MEMORY;      /* the copy is a valid tag */
    }

    /* Create tags container if needed */
    if (!metadata->tags) {
        metadata->tags = metadata_tags_create();
        if (!metadata->tags) {
            result = ID3_PARSE_ERROR_MEMORY;
        }
    }

    if (result == ID3_PARSE_OK) {
        result = read_texts(tag, metadata);
    }
    if (result == ID3_PARSE_OK) {
        result = read_numbers(tag, metadata);
    }
    if (result == ID3_PARSE_OK) {
        result = read_other_frames(tag, metadata);
    }

    ID3v2_Tag_free(tag);
    return result;
}
