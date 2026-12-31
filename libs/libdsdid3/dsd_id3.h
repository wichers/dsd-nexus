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

/**
 * @file dsd_id3.h
 * @brief Writer for ID3v2.3 and ID3v2.4 tags with text frames and a cover
 *
 * ID3v2.4 tags have UTF-8 texts. ID3v2.3 does not know those: texts are ISO-8859-1 if they are
 * plain ASCII, which every player reads, and UTF-16 with a byte order mark if not.
 *
 * The setters of id3v2lib write ISO-8859-1 or UTF-16 and keep one frame per id,
 * which leaves no room for a second user-defined text.
 */

#ifndef LIBDSDID3_DSD_ID3_H
#define LIBDSDID3_DSD_ID3_H

#include <id3v2lib.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/** A tag in the making. It remembers a failure, so only dsd_id3_finish() needs a check. */
typedef struct dsd_id3_writer_s {
    ID3v2_Tag *tag;
    int version;
    bool failed;
} dsd_id3_writer_t;

/**
 * Start a tag, end it with dsd_id3_finish().
 * @param version 3 or 4. The caller only adds frames that this version has.
 */
void dsd_id3_begin(dsd_id3_writer_t *writer, int version);

/**
 * Add a text frame.
 * @param id Frame id that starts with T, not TXXX
 * @param text UTF-8 text; nothing is added if it is NULL or empty
 */
void dsd_id3_add_text(dsd_id3_writer_t *writer, const char *id, const char *text);

/**
 * Add a user-defined text frame (TXXX).
 * @param description UTF-8 name of the text
 * @param text UTF-8 text; nothing is added if it is NULL or empty
 */
void dsd_id3_add_user_text(dsd_id3_writer_t *writer, const char *description, const char *text);

/**
 * Add a picture as the front cover (APIC).
 * @param mime_type Such as "image/jpeg"
 * @param data Contents of the image file; nothing is added if it is NULL
 */
void dsd_id3_add_picture(dsd_id3_writer_t *writer, const char *mime_type, const uint8_t *data,
                         size_t size);

/**
 * Release the writer and return the tag.
 * @param size Size of the tag, 0 on failure
 * @return Free with free(); NULL if any part of the tag could not be made
 */
uint8_t *dsd_id3_finish(dsd_id3_writer_t *writer, size_t *size);

#endif /* LIBDSDID3_DSD_ID3_H */
