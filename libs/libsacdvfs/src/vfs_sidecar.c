/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Tag edits, kept in an XML file next to the disc image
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

#include "vfs_sidecar.h"

#include <libsautil/base64.h>
#include <libsautil/compat.h>
#include <libsautil/log.h>
#include <libsautil/mem.h>
#include <libsautil/sa_path.h>
#include <libsautil/sastring.h>
#include <libsautil/sxmlc.h>

#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef _WIN32
#include <unistd.h>
#endif

static const char *const area_types[VFS_AREA_COUNT] = {
    [SACD_VFS_AREA_STEREO] = "stereo",
    [SACD_VFS_AREA_MULTICHANNEL] = "multichannel",
};

/* =============================================================================
 * Loading
 * ===========================================================================*/

static int read_text_file(const char *path, char **text)
{
    FILE *fp;
    int64_t size = -1;
    int result = SACD_VFS_ERROR_IO;

    *text = NULL;
    errno = 0;
    fp = sa_fopen(path, "rb");
    if (!fp) {
        /* The name of an image can be too long to add ".xml" */
        return errno == ENOENT || errno == ENAMETOOLONG ? SACD_VFS_OK : SACD_VFS_ERROR_IO;
    }
    if (sa_fseek64(fp, 0, SEEK_END) == 0) {
        size = sa_ftell64(fp);
    }
    if (size >= 0 && size < INT_MAX && sa_fseek64(fp, 0, SEEK_SET) == 0) {
        char *buffer = (char *)sa_malloc((size_t)size + 1);

        if (!buffer) {
            result = SACD_VFS_ERROR_MEMORY;
        } else if (fread(buffer, 1, (size_t)size, fp) == (size_t)size) {
            buffer[size] = '\0';
            *text = buffer;
            result = SACD_VFS_OK;
        } else {
            sa_free(buffer);
        }
    }
    fclose(fp);
    return result;
}

static const char *get_attribute(const XMLNode *node, const char *name)
{
    for (int i = 0; i < node->n_attributes; i++) {
        if (strcmp(node->attributes[i].name, name) == 0) {
            return node->attributes[i].value;
        }
    }
    return NULL;
}

static bool is_element(const XMLNode *node, const char *tag)
{
    return node && node->tag && strcmp(node->tag, tag) == 0;
}

/** Remove the white space that other programs add when they lay out XML. */
static size_t remove_white_space(char *text)
{
    size_t length = 0;

    for (const char *p = text; *p; p++) {
        if (!strchr(" \t\r\n", *p)) {
            text[length++] = *p;
        }
    }
    text[length] = '\0';
    return length;
}

static int apply_edit(char *base64, vfs_track_t *track)
{
    const size_t length = base64 ? remove_white_space(base64) : 0;
    uint8_t *data = NULL;
    int size = 0;

    if (length > 0) {
        /* The size macro rounds down */
        const size_t capacity = length / 4 * 3 + 3;

        data = (uint8_t *)sa_malloc(capacity);
        if (!data) {
            return SACD_VFS_ERROR_MEMORY;
        }
        size = sa_base64_decode(data, base64, (int)capacity);
        if (size <= 0) {
            sa_free(data);
            return SACD_VFS_ERROR_FORMAT;
        }
    }
    if (track->unsaved) {
        sa_free(data);
    } else {
        vfs_track_set_edit(track, (vfs_tag_t){.data = data, .size = (size_t)size});
    }
    return SACD_VFS_OK;
}

static int apply_track(const XMLNode *node, vfs_area_info_t *area)
{
    const char *number_text = get_attribute(node, "number");
    const int number = number_text ? atoi(number_text) : 0;

    if (number < 1 || number > area->track_count) {
        return SACD_VFS_ERROR_FORMAT;
    }
    for (int i = 0; i < node->n_children; i++) {
        if (is_element(node->children[i], "Id3")) {
            return apply_edit(node->children[i]->text, &area->tracks[number - 1]);
        }
    }
    return SACD_VFS_ERROR_FORMAT;
}

/** Combine the results of two parts. Lack of memory says nothing about the file, so it goes first. */
static int worst_of(int a, int b)
{
    if (a == SACD_VFS_ERROR_MEMORY || b == SACD_VFS_ERROR_MEMORY) {
        return SACD_VFS_ERROR_MEMORY;
    }
    return a != SACD_VFS_OK ? a : b;
}

static int apply_area(const XMLNode *node, vfs_disc_t *disc)
{
    const char *type = get_attribute(node, "type");
    int result = SACD_VFS_OK;

    for (int i = 0; type && i < VFS_AREA_COUNT; i++) {
        if (strcmp(type, area_types[i]) == 0) {
            for (int t = 0; t < node->n_children; t++) {
                if (is_element(node->children[t], "Track")) {
                    result = worst_of(result, apply_track(node->children[t], &disc->areas[i]));
                }
            }
            return result;
        }
    }
    return SACD_VFS_ERROR_FORMAT;
}

int vfs_sidecar_load(const char *path, vfs_disc_t *disc)
{
    char *text;
    XMLDoc doc = {0};
    int result = read_text_file(path, &text);
    const XMLNode *root;

    if (result != SACD_VFS_OK || !text) {
        return result;
    }
    if (!XMLDoc_init(&doc)) {
        sa_free(text);
        return SACD_VFS_ERROR_MEMORY;
    }
    result = SACD_VFS_ERROR_FORMAT;
    root = XMLDoc_parse_buffer_DOM(text, path, &doc) ? XMLDoc_root(&doc) : NULL;
    if (is_element(root, "SacdId3Overlay")) {
        result = SACD_VFS_OK;
        for (int i = 0; i < root->n_children; i++) {
            if (is_element(root->children[i], "Area")) {
                result = worst_of(result, apply_area(root->children[i], disc));
            }
        }
    }
    XMLDoc_free(&doc);
    sa_free(text);
    return result;
}

/* =============================================================================
 * Saving
 * ===========================================================================*/

static void write_escaped(FILE *fp, const char *text)
{
    for (; *text; text++) {
        switch (*text) {
        case '&': fputs("&amp;", fp); break;
        case '<': fputs("&lt;", fp); break;
        case '>': fputs("&gt;", fp); break;
        case '"': fputs("&quot;", fp); break;
        default: fputc(*text, fp); break;
        }
    }
}

static bool write_track(FILE *fp, int number, const vfs_tag_t *tag)
{
    char *base64 = NULL;

    if (tag->size > 0) {
        const size_t size = SA_BASE64_SIZE(tag->size);

        base64 = (char *)sa_malloc(size);
        if (!base64 || !sa_base64_encode(base64, (int)size, tag->data, (int)tag->size)) {
            sa_free(base64);
            return false;
        }
    }
    fprintf(fp, "    <Track number=\"%d\">\n      <Id3>", number);
    fputs(base64 ? base64 : "", fp);
    fputs("</Id3>\n    </Track>\n", fp);
    sa_free(base64);
    return true;
}

static bool write_area(FILE *fp, const char *type, const vfs_area_info_t *area)
{
    bool open = false;

    for (int t = 0; t < area->track_count; t++) {
        const vfs_track_t *track = &area->tracks[t];

        if (!track->edited) {
            continue;
        }
        if (!open) {
            fprintf(fp, "  <Area type=\"%s\">\n", type);
            open = true;
        }
        if (!write_track(fp, t + 1, &track->edited_tag)) {
            return false;
        }
    }
    if (open) {
        fputs("  </Area>\n", fp);
    }
    return true;
}

static bool write_file(const char *path, const char *iso_name, const vfs_disc_t *disc)
{
    FILE *fp = sa_fopen(path, "wb");
    bool written = true;

    if (!fp) {
        return false;
    }
    fputs("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<SacdId3Overlay version=\"1.0\" iso=\"", fp);
    write_escaped(fp, iso_name);
    fputs("\">\n", fp);
    for (int i = 0; i < VFS_AREA_COUNT && written; i++) {
        written = write_area(fp, area_types[i], &disc->areas[i]);
    }
    fputs("</SacdId3Overlay>\n", fp);

    written = written && fflush(fp) == 0 && !ferror(fp);
#ifndef _WIN32
    /* The data must be on disk before the rename is */
    written = written && fsync(fileno(fp)) == 0;
#endif
    return fclose(fp) == 0 && written;
}

int vfs_sidecar_save(const char *path, const char *iso_name, const vfs_disc_t *disc)
{
    char *temporary;
    int result = SACD_VFS_OK;

    if (!vfs_disc_has_edits(disc)) {
        return sa_unlink(path) == 0 || errno == ENOENT ? SACD_VFS_OK : SACD_VFS_ERROR_IO;
    }
    temporary = sa_asprintf("%s.tmp", path);
    if (!temporary) {
        return SACD_VFS_ERROR_MEMORY;
    }
    if (!write_file(temporary, iso_name, disc) || sa_rename(temporary, path) != 0) {
        sa_log(NULL, SA_LOG_ERROR, "vfs: cannot write %s: %s\n", path, strerror(errno));
        sa_unlink(temporary);
        result = SACD_VFS_ERROR_IO;
    }
    sa_free(temporary);
    return result;
}

int vfs_sidecar_set_aside(const char *path)
{
    for (int i = 1; i <= 100; i++) {
        char *target = sa_asprintf("%s.bad%d", path, i);
        const bool taken = target && sa_path_exists(target);
        const bool moved = target && !taken && sa_rename(path, target) == 0;

        if (moved) {
            sa_log(NULL, SA_LOG_WARNING, "vfs: unreadable tag file kept as %s\n", target);
        }
        sa_free(target);
        if (!taken) {
            return moved ? SACD_VFS_OK : SACD_VFS_ERROR_IO;
        }
    }
    return SACD_VFS_ERROR_IO;
}
