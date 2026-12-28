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

#include <dsd_id3.h>

#include <string.h>
#include <stdio.h>
#include <stdlib.h>

/*============================================================================
 * Public API
 *============================================================================*/

int dsdpipe_id3_render(const dsdpipe_metadata_t *metadata,
                        uint8_t track_number,
                        uint8_t **out_data,
                        size_t *out_size)
{
    char tmp[64];

    if (!metadata || !out_data || !out_size) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    dsd_id3_writer_t writer;
    dsd_id3_begin(&writer);

    /* TIT2: Track title */
    if (metadata->track_title && metadata->track_title[0]) {
        dsd_id3_add_text(&writer, "TIT2", metadata->track_title);
    }

    /* TALB: Album title */
    if (metadata->album_title && metadata->album_title[0]) {
        dsd_id3_add_text(&writer, "TALB", metadata->album_title);
    }

    /* TPE1: Track artist/performer */
    if (metadata->track_performer && metadata->track_performer[0]) {
        dsd_id3_add_text(&writer, "TPE1", metadata->track_performer);
    } else if (metadata->album_artist && metadata->album_artist[0]) {
        /* Fall back to album artist */
        dsd_id3_add_text(&writer, "TPE1", metadata->album_artist);
    }

    /* TPE2: Album artist */
    if (metadata->album_artist && metadata->album_artist[0]) {
        dsd_id3_add_text(&writer, "TPE2", metadata->album_artist);
    }

    /* TCOM: Composer */
    if (metadata->track_composer && metadata->track_composer[0]) {
        dsd_id3_add_text(&writer, "TCOM", metadata->track_composer);
    }

    /* TEXT: Lyricist/Songwriter */
    if (metadata->track_songwriter && metadata->track_songwriter[0]) {
        dsd_id3_add_text(&writer, "TEXT", metadata->track_songwriter);
    }

    /* TXXX:Arranger */
    if (metadata->track_arranger && metadata->track_arranger[0]) {
        dsd_id3_add_user_text(&writer, "Arranger", metadata->track_arranger);
    }

    /* TXXX:Comment */
    if (metadata->track_message && metadata->track_message[0]) {
        dsd_id3_add_user_text(&writer, "Comment", metadata->track_message);
    }

    /* TSRC: ISRC code */
    if (metadata->isrc[0]) {
        dsd_id3_add_text(&writer, "TSRC", metadata->isrc);
    }

    /* TPUB: Publisher */
    if (metadata->album_publisher && metadata->album_publisher[0]) {
        dsd_id3_add_text(&writer, "TPUB", metadata->album_publisher);
    }

    /* TCOP: Copyright */
    if (metadata->album_copyright && metadata->album_copyright[0]) {
        dsd_id3_add_text(&writer, "TCOP", metadata->album_copyright);
    }

    /* TCON: Genre */
    if (metadata->genre && metadata->genre[0]) {
        dsd_id3_add_text(&writer, "TCON", metadata->genre);
    }

    /* TDRC: Recording date (ISO 8601) */
    if (metadata->year > 0) {
        if (metadata->month > 0 && metadata->day > 0) {
            snprintf(tmp, sizeof(tmp), "%04d-%02d-%02d", metadata->year, metadata->month, metadata->day);
        } else {
            snprintf(tmp, sizeof(tmp), "%04d", metadata->year);
        }
        dsd_id3_add_text(&writer, "TDRC", tmp);
    }

    /* TRCK: Track number/total */
    if (metadata->track_total > 0) {
        snprintf(tmp, sizeof(tmp), "%d/%d", track_number, metadata->track_total);
    } else {
        snprintf(tmp, sizeof(tmp), "%d", track_number);
    }
    dsd_id3_add_text(&writer, "TRCK", tmp);

    /* TPOS: Disc number/total */
    if (metadata->disc_number > 0) {
        if (metadata->disc_total > 0) {
            snprintf(tmp, sizeof(tmp), "%d/%d", metadata->disc_number, metadata->disc_total);
        } else {
            snprintf(tmp, sizeof(tmp), "%d", metadata->disc_number);
        }
        dsd_id3_add_text(&writer, "TPOS", tmp);
    }

    *out_data = dsd_id3_finish(&writer, out_size);
    return *out_data ? DSDPIPE_OK : DSDPIPE_ERROR_OUT_OF_MEMORY;
}
