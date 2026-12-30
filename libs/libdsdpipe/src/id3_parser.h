/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief ID3v2 tag parser for extracting metadata from DSF/DSDIFF files
 * Reads the text frames of ID3v2.2/2.3/2.4 tags into metadata_tags_t.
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

#ifndef LIBDSDPIPE_ID3_PARSER_H
#define LIBDSDPIPE_ID3_PARSER_H

#ifdef __cplusplus
extern "C" {
#endif

#include <libdsdpipe/metadata_tags.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

/*============================================================================
 * Error Codes
 *============================================================================*/

#define ID3_PARSE_OK              0
#define ID3_PARSE_ERROR_INVALID  -1
#define ID3_PARSE_ERROR_MEMORY   -2

/*============================================================================
 * Parser Functions
 *============================================================================*/

/**
 * @brief Parse ID3v2 tag and populate dsdpipe_metadata_t
 *
 * Convenience function that parses ID3 and maps standard frames to
 * the corresponding dsdpipe_metadata_t fields:
 *   TIT2 -> track_title
 *   TPE1 -> track_performer
 *   TPE2 -> album_artist
 *   TALB -> album_title
 *   TCOM -> track_composer
 *   TCON -> genre
 *   TRCK -> track_number, track_total
 *   TPOS -> disc_number, disc_total
 *   TDRC/TYER -> year, month, day
 *   TSRC -> isrc
 *   TPUB -> album_publisher
 *   TCOP -> album_copyright
 *   TEXT -> track_songwriter
 *   COMM, else TXXX:Comment -> track_message
 *   TXXX:Arranger -> track_arranger
 *   APIC -> picture; the front cover, else the first one
 *
 * Text and comment frames are also stored in the tags container, those of an
 * ID3v2.2 tag under their ID3v2.3 names. Damaged parts
 * of a tag are skipped; a tag without readable frames changes nothing.
 *
 * @param data Pointer to ID3v2 data
 * @param size Size of data
 * @param metadata Output metadata structure
 * @return ID3_PARSE_OK on success, error code otherwise
 */
struct dsdpipe_metadata_s;
int id3_parse_to_metadata(const uint8_t *data, size_t size,
                           struct dsdpipe_metadata_s *metadata);

/**
 * @brief Check that data is an ID3v2 tag of which no end is missing
 */
bool id3_is_complete(const uint8_t *data, size_t size);

#ifdef __cplusplus
}
#endif

#endif /* LIBDSDPIPE_ID3_PARSER_H */
