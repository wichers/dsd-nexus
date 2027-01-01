/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026-2027 Alexander Wichers
 *
 * @brief Names of folders and files, made from metadata and a mask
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

#include <libsautil/macros.h>
#include <libsautil/mem.h>
#include <libsautil/sa_path.h>
#include <libsautil/sastring.h>

#include <stdio.h>
#include <string.h>

/* Longest texts in a name, in bytes */
#define MAX_ARTIST 60
#define MAX_TEXT   120
/* They are halved down to this if the name becomes too long */
#define MIN_TEXT   15

/* Longest folder or file name. Leaves room for an extension and for the number of sa_unique_path(). */
#define MAX_NAME   240

#define PIECE_SEPARATOR " - "

typedef enum {
    VAR_ALBUM_ARTIST,
    VAR_ALBUM,
    VAR_YEAR,
    VAR_CATALOG,
    VAR_DISC,
    VAR_GENRE,
    VAR_PUBLISHER,
    VAR_AREA,
    VAR_FIRST_OF_TRACK,
    VAR_TRACK = VAR_FIRST_OF_TRACK,
    VAR_TOTAL_TRACKS,
    VAR_TITLE,
    VAR_ARTIST,
    VAR_COMPOSER,
    VAR_LYRICIST,
    VAR_ISRC,
    VAR_COUNT
} variable_t;

static const char *const s_variables[VAR_COUNT] = {
    [VAR_ALBUM_ARTIST] = "albumartist",
    [VAR_ALBUM] = "album",
    [VAR_YEAR] = "year",
    [VAR_CATALOG] = "catalog",
    [VAR_DISC] = "disc",
    [VAR_GENRE] = "genre",
    [VAR_PUBLISHER] = "publisher",
    [VAR_AREA] = "area",
    [VAR_TRACK] = "track",
    [VAR_TOTAL_TRACKS] = "totaltracks",
    [VAR_TITLE] = "title",
    [VAR_ARTIST] = "artist",
    [VAR_COMPOSER] = "composer",
    [VAR_LYRICIST] = "lyricist",
    [VAR_ISRC] = "isrc",
};

typedef struct {
    char text[VAR_COUNT][MAX_TEXT + 1];
} values_t;

/* The shortest variable in a mask has six characters, "%disc%" */
#define MAX_EXPANDED (DSDPIPE_MAX_NAME_MASK / 6 * MAX_TEXT + DSDPIPE_MAX_NAME_MASK)

typedef struct {
    char text[MAX_EXPANDED + 1];
    size_t length;
    const values_t *values;
    bool has_gap;               /**< Something without text has just been left out */
} output_t;

/*============================================================================
 * Masks
 *============================================================================*/

static bool is_letter(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

static bool is_folder_separator(char c)
{
    return c == '/' || c == '\\';
}

/**
 * Length of the variable at p with both percent signs, or 0 if there is none.
 * A percent sign that isn't followed by letters and another one is ordinary text.
 */
static size_t variable_length(const char *p, const char *end)
{
    const char *q = p + 1;

    if (p >= end || *p != '%') {
        return 0;
    }
    while (q < end && is_letter(*q)) {
        q++;
    }
    return q < end && *q == '%' && q > p + 1 ? (size_t)(q - p) + 1 : 0;
}

/** VAR_COUNT for an unknown one. The length is that of variable_length(). */
static variable_t find_variable(const char *p, size_t length)
{
    int i;

    for (i = 0; i < VAR_COUNT; i++) {
        if (strlen(s_variables[i]) == length - 2 &&
            sa_strncasecmp(p + 1, s_variables[i], length - 2) == 0) {
            break;
        }
    }
    return (variable_t)i;
}

const char *dsdpipe_get_name_variable(size_t index, bool *track_only)
{
    if (index >= VAR_COUNT) {
        return NULL;
    }
    if (track_only) {
        *track_only = index >= VAR_FIRST_OF_TRACK;
    }
    return s_variables[index];
}

bool dsdpipe_mask_has_variable(const char *mask, const char *name)
{
    const char *end = mask ? mask + strlen(mask) : NULL;
    size_t length;

    if (!mask || !name) {
        return false;
    }
    for (const char *p = mask; p < end; p += length ? length : 1) {
        length = variable_length(p, end);
        if (length == strlen(name) + 2 && sa_strncasecmp(p + 1, name, length - 2) == 0) {
            return true;
        }
    }
    return false;
}

dsdpipe_mask_problem_t dsdpipe_check_name_mask(dsdpipe_name_type_t type, const char *mask,
                                               char *variable, size_t variable_size)
{
    const char *end;
    size_t length;
    bool is_empty = true;

    if (variable && variable_size > 0) {
        variable[0] = '\0';
    }
    if (!mask) {
        return DSDPIPE_MASK_EMPTY;
    }
    if (strlen(mask) > DSDPIPE_MAX_NAME_MASK) {
        return DSDPIPE_MASK_TOO_LONG;
    }

    end = mask + strlen(mask);
    for (const char *p = mask; p < end; p += length ? length : 1) {
        length = variable_length(p, end);
        if (length > 0) {
            const variable_t found = find_variable(p, length);

            if (found == VAR_COUNT || (found >= VAR_FIRST_OF_TRACK && type != DSDPIPE_NAME_TRACK)) {
                if (variable && variable_size > 0) {
                    sa_strlcpy(variable, p + 1, SAMIN(variable_size, length - 1));
                }
                return found == VAR_COUNT ? DSDPIPE_MASK_UNKNOWN_VARIABLE
                                          : DSDPIPE_MASK_TRACK_VARIABLE;
            }
            is_empty = false;
        } else if (is_folder_separator(*p)) {
            if (type != DSDPIPE_NAME_ALBUM_FOLDER) {
                return DSDPIPE_MASK_HAS_FOLDER;
            }
        } else if (*p != ' ') {
            is_empty = false;
        }
    }
    if (is_empty) {
        return DSDPIPE_MASK_EMPTY;
    }
    if (type == DSDPIPE_NAME_TRACK &&
        !dsdpipe_mask_has_variable(mask, s_variables[VAR_TRACK])) {
        return DSDPIPE_MASK_NO_TRACK;
    }
    return DSDPIPE_MASK_OK;
}

/*============================================================================
 * Values of the variables
 *============================================================================*/

static void set_text(values_t *values, variable_t variable, const char *text, size_t limit)
{
    char *value = values->text[variable];

    if (text && text[0]) {
        sa_utf8_strlcpy(value, text, limit + 1);
        sa_sanitize_filename(value, limit + 1);
    }
}

/** Takes only the first name of a list. */
static void set_artist(values_t *values, variable_t variable, const char *text, size_t limit)
{
    char *value = values->text[variable];

    limit = SAMIN(limit, MAX_ARTIST);
    if (text && text[0]) {
        sa_extract_first_token(value, text, limit + 1, NULL);
        sa_sanitize_filename(value, limit + 1);
    }
}

static void set_number(values_t *values, variable_t variable, unsigned number)
{
    if (number > 0) {
        snprintf(values->text[variable], sizeof(values->text[variable]), "%u", number);
    }
}

static void get_values(values_t *values, const dsdpipe_metadata_t *metadata, const char *area,
                       size_t limit)
{
    memset(values, 0, sizeof(*values));
    set_artist(values, VAR_ALBUM_ARTIST, metadata->album_artist, limit);
    set_text(values, VAR_ALBUM, metadata->album_title, limit);
    set_number(values, VAR_YEAR, metadata->year);
    set_text(values, VAR_CATALOG, metadata->catalog_number, limit);
    if (metadata->disc_total > 1) {
        set_number(values, VAR_DISC, metadata->disc_number);
    }
    set_text(values, VAR_GENRE, metadata->genre, limit);
    set_text(values, VAR_PUBLISHER, metadata->album_publisher, limit);
    set_text(values, VAR_AREA, area, limit);
    snprintf(values->text[VAR_TRACK], sizeof(values->text[VAR_TRACK]), "%02u",
             metadata->track_number);
    set_number(values, VAR_TOTAL_TRACKS, metadata->track_total);
    set_text(values, VAR_TITLE, metadata->track_title, limit);
    set_artist(values, VAR_ARTIST, dsdpipe_get_best_artist(metadata), limit);
    set_artist(values, VAR_COMPOSER, metadata->track_composer, limit);
    set_artist(values, VAR_LYRICIST, metadata->track_songwriter, limit);
    set_text(values, VAR_ISRC, metadata->isrc, limit);
}

/*============================================================================
 * Expansion
 *============================================================================*/

/** What a part of a mask gave. A part with variables that are all empty is left out. */
typedef struct {
    bool has_variables;
    bool has_text;              /**< Of a variable */
} part_t;

static part_t expand_pieces(output_t *out, const char *p, const char *end);

static void append(output_t *out, const char *text, size_t length)
{
    length = SAMIN(length, MAX_EXPANDED - out->length);
    memcpy(out->text + out->length, text, length);
    out->length += length;
    out->text[out->length] = '\0';
}

/** The bracket that closes the one at p, or NULL */
static const char *find_closing(const char *p, const char *end)
{
    static const char opening[] = "([{", closing[] = ")]}";
    const char *kind = *p ? strchr(opening, *p) : NULL;
    int depth = 0;

    if (!kind) {
        return NULL;
    }
    for (const char *q = p; q < end; q++) {
        if (*q == *kind) {
            depth++;
        } else if (*q == closing[kind - opening] && --depth == 0) {
            return q;
        }
    }
    return NULL;
}

static void leave_out(output_t *out, size_t length)
{
    out->length = length;
    out->text[length] = '\0';
    out->has_gap = true;
}

/** Expand text without a separator, except in brackets */
static part_t expand_piece(output_t *out, const char *p, const char *end)
{
    const size_t start = out->length;
    part_t piece = {false, false};

    out->has_gap = false;
    while (p < end) {
        const size_t length = variable_length(p, end);
        const char *close = find_closing(p, end);

        if (length > 0) {
            const char *value = out->values->text[find_variable(p, length)];

            piece.has_variables = true;
            piece.has_text |= value[0] != '\0';
            out->has_gap = value[0] == '\0';
            append(out, value, strlen(value));
            p += length;
        } else if (close) {
            const size_t before = out->length;
            part_t inner;

            append(out, p, 1);
            inner = expand_pieces(out, p + 1, close);
            if (inner.has_variables && !inner.has_text) {
                leave_out(out, before);
            } else {
                append(out, close, 1);
                out->has_gap = false;
                piece.has_variables |= inner.has_variables;
                piece.has_text |= inner.has_text;
            }
            p = close + 1;
        } else {
            /* Without the text between them, two spaces become one */
            if (*p != ' ' || !out->has_gap ||
                (out->length > start && out->text[out->length - 1] != ' ')) {
                append(out, p, 1);
            }
            if (*p != ' ') {
                out->has_gap = false;
            }
            p++;
        }
    }
    if (out->has_gap) {
        while (out->length > start && out->text[out->length - 1] == ' ') {
            out->text[--out->length] = '\0';
        }
        /* Only brackets, which were left out */
        piece.has_variables |= out->length == start;
    }
    return piece;
}

/** Expand pieces with PIECE_SEPARATOR between them */
static part_t expand_pieces(output_t *out, const char *p, const char *end)
{
    const size_t separator = strlen(PIECE_SEPARATOR);
    const size_t start = out->length;
    part_t all = {false, false};
    bool is_first = true;
    bool is_last = false;

    while (!is_last) {
        const size_t before = out->length;
        const char *stop = p;
        part_t piece;

        while (stop < end && strncmp(stop, PIECE_SEPARATOR, separator) != 0) {
            const char *close = find_closing(stop, end);
            stop = close ? close + 1 : stop + 1;
        }
        is_last = stop >= end;

        if (!is_first) {
            append(out, PIECE_SEPARATOR, separator);
        }
        piece = expand_piece(out, p, stop);
        if (piece.has_variables && !piece.has_text) {
            leave_out(out, before);
        } else {
            is_first = false;
        }
        all.has_variables |= piece.has_variables;
        all.has_text |= piece.has_text;
        p = is_last ? end : stop + separator;
    }
    /* Ordinary text next to a piece that was left out stays */
    all.has_text |= out->length > start;
    return all;
}

/** Expand one folder of a mask, or the whole mask of a file */
static void expand_folder(output_t *out, const values_t *values, const char *p, const char *end)
{
    out->length = 0;
    out->text[0] = '\0';
    out->values = values;
    expand_pieces(out, p, end);
    if (strspn(out->text, " ") == out->length) {
        out->length = 0;
        out->text[0] = '\0';
    }
    sa_sanitize_filename(out->text, sizeof(out->text));
    out->length = strlen(out->text);
}

/** Add a folder or file name to a path. */
static char *join(char *path, const char *name)
{
    char *joined = path ? sa_asprintf("%s/%s", path, name) : sa_strdup(name);

    sa_free(path);
    return joined;
}

/**
 * @param suffix    Goes behind the name
 * @param is_longer Set if a folder or the file has a name that is too long; it is cut off then
 */
static char *expand_mask(const char *mask, const values_t *values, const char *suffix,
                         output_t *out, bool *is_longer)
{
    const size_t limit = MAX_NAME - strlen(suffix);
    const char *end = mask + strlen(mask);
    char last[MAX_NAME + 1] = "";
    char *path = NULL;

    *is_longer = false;
    for (const char *p = mask; p <= end;) {
        const char *stop = p;

        while (stop < end && !is_folder_separator(*stop)) {
            stop++;
        }
        expand_folder(out, values, p, stop);
        if (out->length > 0) {
            if (last[0]) {
                path = join(path, last);
                if (!path) {
                    return NULL;
                }
            }
            *is_longer |= out->length > limit;
            sa_utf8_strlcpy(last, out->text, limit + 1);
        }
        p = stop + 1;
    }

    if (!last[0]) {
        const char *artist = values->text[VAR_ALBUM_ARTIST];
        sa_strlcpy(last, artist[0] ? artist : "Unknown Album", sizeof(last));
    }
    sa_strlcat(last, suffix, sizeof(last));
    return join(path, last);
}

static char *make_name(const char *mask, const dsdpipe_metadata_t *metadata, const char *area,
                       const char *suffix)
{
    values_t *values = (values_t *)sa_malloc(sizeof(*values));
    output_t *out = (output_t *)sa_malloc(sizeof(*out));
    char *name = NULL;
    bool is_longer = true;

    for (size_t limit = MAX_TEXT; values && out && is_longer && limit >= MIN_TEXT; limit /= 2) {
        get_values(values, metadata, area, limit);
        if (!values->text[VAR_TITLE][0] &&
            !(values->text[VAR_ARTIST][0] &&
              dsdpipe_mask_has_variable(mask, s_variables[VAR_ARTIST]))) {
            snprintf(values->text[VAR_TITLE], sizeof(values->text[VAR_TITLE]), "Track %u",
                     metadata->track_number);
        }
        sa_free(name);
        name = expand_mask(mask, values, suffix, out, &is_longer);
        if (!name) {
            break;
        }
    }
    sa_free(values);
    sa_free(out);
    return name;
}

char *dsdpipe_make_name(dsdpipe_name_type_t type, const char *mask,
                        const dsdpipe_metadata_t *metadata, const char *area)
{
    char suffix[32] = "";

    if (!metadata || dsdpipe_check_name_mask(type, mask, NULL, 0) != DSDPIPE_MASK_OK) {
        return NULL;
    }
    if (type != DSDPIPE_NAME_TRACK && metadata->disc_total > 1 && metadata->disc_number > 0 &&
        !dsdpipe_mask_has_variable(mask, s_variables[VAR_DISC])) {
        snprintf(suffix, sizeof(suffix), " (disc %u-%u)", metadata->disc_number,
                 metadata->disc_total);
    }
    return make_name(mask, metadata, area, suffix);
}

/*============================================================================
 * Fixed formats
 *============================================================================*/

const char *dsdpipe_get_track_format_mask(dsdpipe_track_format_t format)
{
    switch (format) {
    case DSDPIPE_TRACK_NUM_ONLY:
        return "%track%";
    case DSDPIPE_TRACK_NUM_ARTIST_TITLE:
        return DSDPIPE_DEFAULT_TRACK_MASK;
    case DSDPIPE_TRACK_NUM_TITLE:
    default:
        return "%track% - %title%";
    }
}

static const char *get_album_format_mask(dsdpipe_album_format_t format)
{
    return format == DSDPIPE_ALBUM_ARTIST_TITLE ? DSDPIPE_DEFAULT_ALBUM_MASK : "%album%";
}

char *dsdpipe_get_track_filename(const dsdpipe_metadata_t *metadata,
                                 dsdpipe_track_format_t format)
{
    return dsdpipe_make_name(DSDPIPE_NAME_TRACK, dsdpipe_get_track_format_mask(format), metadata,
                             NULL);
}

char *dsdpipe_get_album_dir(const dsdpipe_metadata_t *metadata, dsdpipe_album_format_t format)
{
    return dsdpipe_make_name(DSDPIPE_NAME_ALBUM_FOLDER, get_album_format_mask(format), metadata,
                             NULL);
}

char *dsdpipe_get_album_path(const dsdpipe_metadata_t *metadata, dsdpipe_album_format_t format)
{
    char *name, *path;

    if (!metadata) {
        return NULL;
    }
    name = make_name(get_album_format_mask(format), metadata, NULL, "");
    if (!name || metadata->disc_total <= 1 || metadata->disc_number == 0) {
        return name;
    }
#if defined(_WIN32) || defined(WIN32)
    path = sa_asprintf("%s\\Disc %u", name, metadata->disc_number);
#else
    path = sa_asprintf("%s/Disc %u", name, metadata->disc_number);
#endif
    sa_free(name);
    return path;
}

const char *dsdpipe_get_area_name(const dsdpipe_format_t *format)
{
    if (!format || format->channel_count < 2) {
        return NULL;
    }
    return format->channel_count == 2 ? "Stereo" : "Multi-channel";
}

/*============================================================================
 * Files of the sinks
 *============================================================================*/

char *dsdpipe_make_sink_path(const char *folder, const dsdpipe_sink_names_t *names,
                             const dsdpipe_metadata_t *metadata, const char *extension)
{
    char *name = metadata ? dsdpipe_make_name(names->type, names->mask, metadata, names->area)
                          : sa_strdup(names->type == DSDPIPE_NAME_TRACK ? "00" : "edit_master");
    char *path = name ? sa_make_path(folder, NULL, name, extension) : NULL;

    sa_free(name);
    return path;
}
