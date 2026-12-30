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

#include <sacd_sidecar.h>

#include <libsautil/base64.h>
#include <libsautil/compat.h>
#include <libsautil/log.h>
#include <libsautil/mem.h>
#include <libsautil/sa_path.h>
#include <libsautil/sastring.h>

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef _WIN32
#include <unistd.h>
#endif

static const char *area_type(int area)
{
    return sacd_sidecar_area_types[area == SACD_VFS_AREA_STEREO ? SACD_SIDECAR_STEREO
                                                                : SACD_SIDECAR_MULTICHANNEL];
}

/* =============================================================================
 * Loading
 * ===========================================================================*/

static sacd_sidecar_result_t apply_edit(void *opaque, sacd_sidecar_area_t area, int number,
                                        uint8_t *tag, size_t size)
{
    vfs_disc_t *disc = (vfs_disc_t *)opaque;
    vfs_area_info_t *info = &disc->areas[area == SACD_SIDECAR_STEREO ? SACD_VFS_AREA_STEREO
                                                                     : SACD_VFS_AREA_MULTICHANNEL];

    if (number > info->track_count) {
        sa_free(tag);
        return SACD_SIDECAR_ERROR_FORMAT;
    }
    if (info->tracks[number - 1].unsaved) {
        sa_free(tag);
    } else {
        vfs_track_set_edit(&info->tracks[number - 1], (vfs_tag_t){.data = tag, .size = size});
    }
    return SACD_SIDECAR_OK;
}

int vfs_sidecar_load(const char *path, vfs_disc_t *disc)
{
    switch (sacd_sidecar_read(path, apply_edit, disc)) {
    case SACD_SIDECAR_OK: return SACD_VFS_OK;
    case SACD_SIDECAR_ERROR_FORMAT: return SACD_VFS_ERROR_FORMAT;
    case SACD_SIDECAR_ERROR_MEMORY: return SACD_VFS_ERROR_MEMORY;
    default: return SACD_VFS_ERROR_IO;
    }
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
        written = write_area(fp, area_type(i), &disc->areas[i]);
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
