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

#include "dsd_id3.h"

#include <libsautil/sastring.h>

#include <stdlib.h>
#include <string.h>

void dsd_id3_begin(dsd_id3_writer_t *writer, int version)
{
    writer->tag = ID3v2_Tag_new_empty();
    writer->version = version;
    writer->failed = writer->tag == NULL;
    if (writer->tag) {
        writer->tag->header->major_version = (char)version;
    }
}

/** Start the content of a frame, with room for size bytes after the encoding */
static char *new_content(dsd_id3_writer_t *writer, char encoding, size_t size)
{
    char *content = writer->failed ? NULL : (char *)malloc(1 + size);

    if (content) {
        content[0] = encoding;
    } else {
        writer->failed = true;
    }
    return content;
}

/** Add a frame and release its content */
static void add_frame(dsd_id3_writer_t *writer, const char *id, char *content, size_t size)
{
    ID3v2_BinaryFrameInput input = {
        .id = id,
        .flags = "\0\0",
        .size = (int)size,
        .data = content,
    };
    const unsigned int previous_size = writer->tag->header->tag_size;

    ID3v2_Tag_add_binary_frame(writer->tag, &input);
    free(content);

    /* It has no result, but the tag only grows if the frame was added */
    writer->failed = writer->tag->header->tag_size <= previous_size;
}

static bool is_ascii(const char *text)
{
    while (*text && !(*text & 0x80)) {
        text++;
    }
    return *text == '\0';
}

static char *put_utf16_unit(char *out, unsigned int unit)
{
    *out++ = (char)(unit & 0xFF);
    *out++ = (char)(unit >> 8);
    return out;
}

/** Write UTF-8 text as UTF-16 with a byte order mark and a final zero, at most 2 * strlen + 4 bytes */
static char *put_utf16(char *out, const char *text)
{
    const uint8_t *next = (const uint8_t *)text;
    const uint8_t *end = next + strlen(text);

    out = put_utf16_unit(out, 0xFEFF);
    while (next < end) {
        int32_t code;

        if (sa_utf8_decode(&code, &next, end, 0) < 0) {
            code = 0xFFFD;
        }
        if (code >= 0x10000) {
            code -= 0x10000;
            out = put_utf16_unit(out, 0xD800 | (unsigned int)code >> 10);
            code = 0xDC00 | (code & 0x3FF);
        }
        out = put_utf16_unit(out, (unsigned int)code);
    }
    return put_utf16_unit(out, 0);
}

static char *put_utf8(char *out, const char *text)
{
    const size_t size = strlen(text) + 1;

    memcpy(out, text, size);
    return out + size;
}

/** Add a frame with one or two texts, which share an encoding */
static void add_texts(dsd_id3_writer_t *writer, const char *id, const char *description,
                      const char *text)
{
    const char *const texts[] = {description, text};
    char encoding = ID3v2_ENCODING_UTF8;
    size_t size = 0;

    if (writer->version == 3) {
        encoding = ((!description || is_ascii(description)) && is_ascii(text))
                       ? ID3v2_ENCODING_ISO
                       : ID3v2_ENCODING_UNICODE;
    }
    for (int i = 0; i < 2; i++) {
        size += texts[i] ? 2 * strlen(texts[i]) + 4 : 0;
    }

    char *content = new_content(writer, encoding, size);
    if (!content) {
        return;
    }
    char *end = content + 1;
    for (int i = 0; i < 2; i++) {
        if (texts[i]) {
            end = encoding == ID3v2_ENCODING_UNICODE ? put_utf16(end, texts[i])
                                                     : put_utf8(end, texts[i]);
        }
    }
    add_frame(writer, id, content, (size_t)(end - content));
}

void dsd_id3_add_text(dsd_id3_writer_t *writer, const char *id, const char *text)
{
    if (text && text[0]) {
        add_texts(writer, id, NULL, text);
    }
}

void dsd_id3_add_user_text(dsd_id3_writer_t *writer, const char *description, const char *text)
{
    if (text && text[0]) {
        add_texts(writer, "TXXX", description, text);
    }
}

void dsd_id3_add_picture(dsd_id3_writer_t *writer, const char *mime_type, const uint8_t *data,
                         size_t size)
{
    if (!data) {
        return;
    }

    /* The encoding is that of the description, which is empty */
    char *content = new_content(writer,
                                writer->version == 3 ? ID3v2_ENCODING_ISO : ID3v2_ENCODING_UTF8,
                                strlen(mime_type) + 3 + size);
    if (!content) {
        return;
    }
    char *end = put_utf8(content + 1, mime_type);
    *end++ = 3;     /* front cover */
    *end++ = '\0';  /* no description */
    memcpy(end, data, size);
    add_frame(writer, "APIC", content, (size_t)(end - content) + size);
}

uint8_t *dsd_id3_finish(dsd_id3_writer_t *writer, size_t *size)
{
    int tag_size = 0;
    char *data = writer->failed ? NULL : ID3v2_write_tag_to_buffer(writer->tag, &tag_size);

    if (writer->tag) {
        ID3v2_Tag_free(writer->tag);
        writer->tag = NULL;
    }
    *size = (size_t)tag_size;
    return (uint8_t *)data;
}
