/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Texts of a track for formats that store them as names and values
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

#include "track_texts.h"

#include <libdsdpipe/metadata_tags.h>

#include <stdio.h>
#include <string.h>

typedef struct {
    void *ctx;
    dsdpipe_track_text_fn add;
} receiver_t;

static void add_text(const receiver_t *receiver, const char *name, const char *value)
{
    if (value && value[0] != '\0') {
        receiver->add(receiver->ctx, name, value);
    }
}

/** @param total 0 if unknown */
static void add_number(const receiver_t *receiver, const char *name, unsigned number,
                       unsigned total)
{
    char text[24];

    if (number == 0) {
        return;
    }
    if (total > 0) {
        snprintf(text, sizeof(text), "%u/%u", number, total);
    } else {
        snprintf(text, sizeof(text), "%u", number);
    }
    receiver->add(receiver->ctx, name, text);
}

static int add_user_text(void *ctx, const char *key, const char *value)
{
    static const char prefix[] = "TXXX:";
    const size_t length = sizeof(prefix) - 1;

    if (strncmp(key, prefix, length) == 0 && key[length] != '\0') {
        add_text((const receiver_t *)ctx, key + length, value);
    }
    return 0;
}

void dsdpipe_enumerate_track_texts(const dsdpipe_metadata_t *metadata, uint8_t track_number,
                                   void *ctx, dsdpipe_track_text_fn add)
{
    receiver_t receiver = {ctx, add};

    add_text(&receiver, "ALBUM", metadata->album_title);
    add_text(&receiver, "ALBUMARTIST", metadata->album_artist);
    add_text(&receiver, "GENRE", metadata->genre);
    add_text(&receiver, "PUBLISHER", metadata->album_publisher);
    add_text(&receiver, "COPYRIGHT", metadata->album_copyright);
    add_number(&receiver, "DATE", metadata->year, 0);

    add_text(&receiver, "TITLE", metadata->track_title);
    add_text(&receiver, "ARTIST", metadata->track_performer);
    add_text(&receiver, "COMPOSER", metadata->track_composer);
    add_text(&receiver, "ARRANGER", metadata->track_arranger);
    add_text(&receiver, "LYRICIST", metadata->track_songwriter);
    add_text(&receiver, "COMMENT", metadata->track_message);
    add_text(&receiver, "ISRC", metadata->isrc);
    add_number(&receiver, "TRACKNUMBER", dsdpipe_number_in_album(metadata, track_number),
               metadata->track_total);
    add_number(&receiver, "DISCNUMBER", metadata->disc_number, metadata->disc_total);

    metadata_tags_enumerate(metadata->tags, &receiver, add_user_text);
}
