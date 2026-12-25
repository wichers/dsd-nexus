/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Character set conversion utilities for SACD text metadata.
 * SACD discs store text metadata (album titles, artist names, track titles)
 * in various character encodings depending on the disc's region. The encoding
 * is identified by a codepage index stored in the disc's Text Channel
 * information (see text_channels_t::character_set_code).
 * This module converts SACD text from its native encoding to UTF-8 for
 * consistent handling throughout the application.
 * ### Supported Codepage Indices
 * | Index | Encoding       | Description                        |
 * |:------|:---------------|:-----------------------------------|
 * | 0     | ISO 646 / ASCII| System default (ASCII approximation)|
 * | 1     | US-ASCII       | ISO 646 International Reference    |
 * | 2     | ISO 8859-1     | Latin-1 (Western European)         |
 * | 3     | Shift-JIS      | Japanese (RIS-506 Music Shift-JIS) |
 * | 4     | KSC 5601       | Korean                             |
 * | 5     | GB 2312        | Simplified Chinese                 |
 * | 6     | Big5           | Traditional Chinese                |
 * | 7     | ISO 8859-1     | Latin-1 (fallback)                 |
 * @note On Windows, conversion uses MultiByteToWideChar/WideCharToMultiByte.
 *       On POSIX, conversion uses iconv.
 * @see text_channels_t for character set code definitions in the disc TOC
 * @see character_set_t for the codepage index enumeration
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

#ifndef LIBSACD_SACD_CHARSET_H
#define LIBSACD_SACD_CHARSET_H

#include <stddef.h>
#include <stdint.h>

/**
 * @brief Convert a text from the disc to UTF-8
 *
 * @param[in] max_len         Bytes available; a zero byte ends the text earlier, in every
 *                            character set
 * @param[in] codepage_index  character_set_t; escape bits above it are ignored
 * @return Text to free with sa_free(), or NULL if there is none
 */
char *sacd_special_string_to_utf8(const char *str, size_t max_len, uint8_t codepage_index);

#endif /* LIBSACD_SACD_CHARSET_H */
