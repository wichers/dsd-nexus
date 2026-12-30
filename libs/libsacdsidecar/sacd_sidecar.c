/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Reader for the tag edits in the XML file next to a disc image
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

#include "sacd_sidecar.h"

#include <libsautil/base64.h>
#include <libsautil/compat.h>
#include <libsautil/mem.h>
#include <libsautil/sa_path.h>
#include <libsautil/sastring.h>
#include <libsautil/sxmlc.h>

#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *const sacd_sidecar_area_types[SACD_SIDECAR_AREA_COUNT] = {
    [SACD_SIDECAR_STEREO] = "stereo",
    [SACD_SIDECAR_MULTICHANNEL] = "multichannel",
};

static sacd_sidecar_result_t read_text_file(const char *path, char **text)
{
    FILE *fp;
    int64_t size = -1;
    sacd_sidecar_result_t result = SACD_SIDECAR_ERROR_IO;

    *text = NULL;
    errno = 0;
    fp = sa_fopen(path, "rb");
    if (!fp) {
        /* The name of an image can be too long to add ".xml" */
        return errno == ENOENT || errno == ENAMETOOLONG ? SACD_SIDECAR_OK : SACD_SIDECAR_ERROR_IO;
    }
    if (sa_fseek64(fp, 0, SEEK_END) == 0) {
        size = sa_ftell64(fp);
    }
    if (size >= 0 && size < INT_MAX && sa_fseek64(fp, 0, SEEK_SET) == 0) {
        char *buffer = (char *)sa_malloc((size_t)size + 1);

        if (!buffer) {
            result = SACD_SIDECAR_ERROR_MEMORY;
        } else if (fread(buffer, 1, (size_t)size, fp) == (size_t)size) {
            buffer[size] = '\0';
            *text = buffer;
            result = SACD_SIDECAR_OK;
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

typedef struct {
    sacd_sidecar_edit_fn edit;
    void *opaque;
} receiver_t;

static sacd_sidecar_result_t report_edit(char *base64, const receiver_t *receiver,
                                         sacd_sidecar_area_t area, int track)
{
    const size_t length = base64 ? remove_white_space(base64) : 0;
    uint8_t *data = NULL;
    int size = 0;

    if (length > 0) {
        /* The size macro rounds down */
        const size_t capacity = length / 4 * 3 + 3;

        data = (uint8_t *)sa_malloc(capacity);
        if (!data) {
            return SACD_SIDECAR_ERROR_MEMORY;
        }
        size = sa_base64_decode(data, base64, (int)capacity);
        if (size <= 0) {
            sa_free(data);
            return SACD_SIDECAR_ERROR_FORMAT;
        }
    }
    return receiver->edit(receiver->opaque, area, track, data, (size_t)size);
}

static sacd_sidecar_result_t report_track(const XMLNode *node, const receiver_t *receiver,
                                          sacd_sidecar_area_t area)
{
    const char *number_text = get_attribute(node, "number");
    const int number = number_text ? atoi(number_text) : 0;

    if (number < 1) {
        return SACD_SIDECAR_ERROR_FORMAT;
    }
    for (int i = 0; i < node->n_children; i++) {
        if (is_element(node->children[i], "Id3")) {
            return report_edit(node->children[i]->text, receiver, area, number);
        }
    }
    return SACD_SIDECAR_ERROR_FORMAT;
}

/** Combine the results of two parts. Lack of memory says nothing about the file, so it goes first. */
static sacd_sidecar_result_t worst_of(sacd_sidecar_result_t a, sacd_sidecar_result_t b)
{
    if (a == SACD_SIDECAR_ERROR_MEMORY || b == SACD_SIDECAR_ERROR_MEMORY) {
        return SACD_SIDECAR_ERROR_MEMORY;
    }
    return a != SACD_SIDECAR_OK ? a : b;
}

static sacd_sidecar_result_t report_area(const XMLNode *node, const receiver_t *receiver)
{
    const char *type = get_attribute(node, "type");
    sacd_sidecar_result_t result = SACD_SIDECAR_OK;

    for (int i = 0; type && i < SACD_SIDECAR_AREA_COUNT; i++) {
        if (strcmp(type, sacd_sidecar_area_types[i]) == 0) {
            for (int t = 0; t < node->n_children; t++) {
                if (is_element(node->children[t], "Track")) {
                    result = worst_of(result, report_track(node->children[t], receiver,
                                                           (sacd_sidecar_area_t)i));
                }
            }
            return result;
        }
    }
    return SACD_SIDECAR_ERROR_FORMAT;
}

char *sacd_sidecar_path(const char *iso_path)
{
    return sa_asprintf("%s.xml", iso_path);
}

sacd_sidecar_result_t sacd_sidecar_read(const char *path, sacd_sidecar_edit_fn edit,
                                        void *opaque)
{
    const receiver_t receiver = {edit, opaque};
    char *text;
    XMLDoc doc = {0};
    sacd_sidecar_result_t result = read_text_file(path, &text);
    const XMLNode *root;

    if (result != SACD_SIDECAR_OK || !text) {
        return result;
    }
    if (!XMLDoc_init(&doc)) {
        sa_free(text);
        return SACD_SIDECAR_ERROR_MEMORY;
    }
    result = SACD_SIDECAR_ERROR_FORMAT;
    root = XMLDoc_parse_buffer_DOM(text, path, &doc) ? XMLDoc_root(&doc) : NULL;
    if (is_element(root, "SacdId3Overlay")) {
        result = SACD_SIDECAR_OK;
        for (int i = 0; i < root->n_children; i++) {
            if (is_element(root->children[i], "Area")) {
                result = worst_of(result, report_area(root->children[i], &receiver));
            }
        }
    }
    XMLDoc_free(&doc);
    sa_free(text);
    return result;
}
