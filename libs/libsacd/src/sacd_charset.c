/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Character set conversion utilities for SACD text metadata.
 * SACD discs store text in various character encodings depending on region.
 * This module converts these encodings to UTF-8 for consistent handling.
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

#include "sacd_charset.h"

#include <stdint.h>
#include <string.h>
#include <libsautil/log.h>
#include <libsautil/mem.h>

/* Maximum number of supported codepage indices (0-7) */
#define CODEPAGE_INDEX_MASK 0x07
#define CODEPAGE_COUNT      8

/* ============================================================================
 * Codepage Definitions
 *
 * SACD character set codes (from SACD specification):
 *   0 = ISO 646 (US-ASCII equivalent)
 *   1 = ISO 646 (US-ASCII)
 *   2 = ISO 8859-1 (Latin-1, Western European)
 *   3 = Shift-JIS (Japanese)
 *   4 = KSC 5601 (Korean)
 *   5 = GB 2312 (Simplified Chinese)
 *   6 = Big5 (Traditional Chinese)
 *   7 = ISO 8859-1 (fallback)
 * ============================================================================ */

#ifdef _WIN32
/* ============================================================================
 * Windows Implementation (MultiByteToWideChar / WideCharToMultiByte)
 * ============================================================================ */

#include <windows.h>

/**
 * Windows codepage identifiers corresponding to SACD character set codes.
 */
static const uint32_t codepage_ids[CODEPAGE_COUNT] = {
    CP_ACP,     /* 0: System default (ISO 646 approximation) */
    20127,      /* 1: US-ASCII */
    0,          /* 2: Latin-1, see latin1_to_utf8() */
    932,        /* 3: Shift-JIS (Japanese) */
    949,        /* 4: KSC 5601 / EUC-KR (Korean) */
    936,        /* 5: GB 2312 / GBK (Simplified Chinese) */
    950,        /* 6: Big5 (Traditional Chinese) */
    0,          /* 7: Latin-1 */
};

static char *convert(const char *str, size_t length, uint8_t index)
{
    const UINT codepage = codepage_ids[index];
    const int wide_length = MultiByteToWideChar(codepage, 0, str, (int)length, NULL, 0);
    wchar_t *wide;
    char *utf8 = NULL;
    int utf8_length;

    if (wide_length <= 0) {
        return NULL;
    }
    wide = (wchar_t *)sa_malloc((size_t)wide_length * sizeof(*wide));
    if (!wide) {
        return NULL;
    }

    MultiByteToWideChar(codepage, 0, str, (int)length, wide, wide_length);
    utf8_length = WideCharToMultiByte(CP_UTF8, 0, wide, wide_length, NULL, 0, NULL, NULL);
    if (utf8_length > 0) {
        utf8 = (char *)sa_malloc((size_t)utf8_length + 1);
    }
    if (utf8) {
        WideCharToMultiByte(CP_UTF8, 0, wide, wide_length, utf8, utf8_length, NULL, NULL);
        utf8[utf8_length] = '\0';
    }

    sa_free(wide);
    return utf8;
}

#else
/* ============================================================================
 * POSIX Implementation (iconv)
 * ============================================================================ */

#include <iconv.h>
#include <errno.h>

/**
 * iconv charset names corresponding to SACD character set codes. The names of
 * the bare standards are not known to every iconv, those of their supersets are.
 */
static const char *iconv_charsets[CODEPAGE_COUNT] = {
    "US-ASCII",     /* 0: ISO 646 */
    "US-ASCII",     /* 1: ISO 646 */
    NULL,           /* 2: Latin-1, see latin1_to_utf8() */
    "CP932",        /* 3: Shift-JIS (Japanese) */
    "CP949",        /* 4: Korean */
    "GBK",          /* 5: Simplified Chinese */
    "BIG5",         /* 6: Traditional Chinese */
    NULL,           /* 7: Latin-1 */
};

static char *convert(const char *str, size_t length, uint8_t index)
{
    /* No character set used on discs has a byte that takes more than three in UTF-8 */
    const size_t utf8_size = length * 3 + 1;
    char *utf8 = (char *)sa_malloc(utf8_size);
    char *input = (char *)str;
    char *output = utf8;
    size_t input_left = length;
    size_t output_left = utf8_size - 1;
    iconv_t cd;

    if (!utf8) {
        return NULL;
    }
    cd = iconv_open("UTF-8", iconv_charsets[index]);
    if (cd == (iconv_t)-1) {
        sa_log(NULL, SA_LOG_WARNING, "sacd: this system cannot convert %s, text left out\n",
               iconv_charsets[index]);
        sa_free(utf8);
        return NULL;
    }

    while (input_left > 0 &&
           iconv(cd, &input, &input_left, &output, &output_left) == (size_t)-1) {
        if (errno != EILSEQ) {
            break;
        }
        /* Leave out what is not valid */
        input++;
        input_left--;
    }

    iconv_close(cd);
    *output = '\0';
    return utf8;
}

#endif /* _WIN32 */

static int is_ascii(const char *str, size_t length)
{
    size_t i;

    for (i = 0; i < length; i++) {
        if ((uint8_t)str[i] >= 0x80) {
            return 0;
        }
    }
    return 1;
}

/** Covers nearly every disc without the conversion tables, which small systems lack. */
static char *latin1_to_utf8(const char *str, size_t length)
{
    char *utf8 = (char *)sa_malloc(length * 2 + 1);
    char *output = utf8;
    size_t i;

    if (!utf8) {
        return NULL;
    }
    for (i = 0; i < length; i++) {
        const uint8_t c = (uint8_t)str[i];

        if (c < 0x80) {
            *output++ = (char)c;
        } else {
            *output++ = (char)(0xC0 | (c >> 6));
            *output++ = (char)(0x80 | (c & 0x3F));
        }
    }
    *output = '\0';
    return utf8;
}

char *sacd_special_string_to_utf8(const char *str, size_t max_len, uint8_t codepage_index)
{
    const uint8_t index = codepage_index & CODEPAGE_INDEX_MASK;
    const char *end;
    size_t length;
    char *utf8;

    if (!str || max_len == 0) {
        return NULL;
    }
    end = (const char *)memchr(str, 0, max_len);
    length = end ? (size_t)(end - str) : max_len;
    /* ASCII is the same in every character set used on discs */
    utf8 = index == 2 || index == 7 || is_ascii(str, length) ? latin1_to_utf8(str, length)
                                                             : convert(str, length, index);
    if (utf8 && utf8[0] == '\0') {
        sa_free(utf8);
        return NULL;
    }
    return utf8;
}
