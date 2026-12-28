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

#include <stdlib.h>
#include <string.h>

void dsd_id3_begin(dsd_id3_writer_t *writer)
{
    writer->tag = ID3v2_Tag_new_empty();
    writer->failed = writer->tag == NULL;
    if (writer->tag) {
        writer->tag->header->major_version = 4;
    }
}

/** Add a frame with an encoding byte, an optional description and a text */
static void add_frame(dsd_id3_writer_t *writer, const char *id, const char *description,
                      const char *text)
{
    if (writer->failed || !text || !text[0]) {
        return;
    }

    const size_t description_size = description ? strlen(description) + 1 : 0;
    const size_t text_size = strlen(text) + 1;
    const size_t size = 1 + description_size + text_size;
    char *data = (char *)malloc(size);

    if (!data) {
        writer->failed = true;
        return;
    }
    data[0] = ID3v2_ENCODING_UTF8;
    if (description) {
        memcpy(data + 1, description, description_size);
    }
    memcpy(data + 1 + description_size, text, text_size);

    ID3v2_BinaryFrameInput input = {
        .id = id,
        .flags = "\0\0",
        .size = (int)size,
        .data = data,
    };
    const unsigned int previous_size = writer->tag->header->tag_size;
    ID3v2_Tag_add_binary_frame(writer->tag, &input);
    free(data);

    /* It has no result, but the tag only grows if the frame was added */
    writer->failed = writer->tag->header->tag_size <= previous_size;
}

void dsd_id3_add_text(dsd_id3_writer_t *writer, const char *id, const char *text)
{
    add_frame(writer, id, NULL, text);
}

void dsd_id3_add_user_text(dsd_id3_writer_t *writer, const char *description, const char *text)
{
    add_frame(writer, "TXXX", description, text);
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
