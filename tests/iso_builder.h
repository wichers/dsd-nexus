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
 * @file iso_builder.h
 * @brief Builds small SACD images in memory, for tests to read and to damage
 */

#ifndef TESTS_ISO_BUILDER_H
#define TESTS_ISO_BUILDER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <libsacd/sacd.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ISO_SECTOR 2048
#define ISO_MASTER_TOC_LSN 510
#define ISO_MASTER_TOC_STEP 10      /* Between its three copies */
#define ISO_MAX_TRACKS 255
#define ISO_ACCESS_STEP 10          /* Frames for each entry of the access list */

/* Sectors of an area TOC, in the order the builder writes them */
#define ISO_AREA_TRACK_LSNS 1
#define ISO_AREA_TRACK_TIMES 2
#define ISO_AREA_CODES 3
#define ISO_AREA_ACCESS_LIST 5
#define ISO_AREA_INDEX_LIST 37
#define ISO_AREA_TEXTS 38
#define ISO_AREA_TEXT_SECTORS 32    /* Offsets into the texts have 16 bits */
#define ISO_AREA_SECTORS (ISO_AREA_TEXTS + ISO_AREA_TEXT_SECTORS)

typedef struct iso_track_s {
    uint32_t pause;                 /* Frames before the start of the track */
    uint32_t frames;
    const char *title;              /* Texts are in the character set of the channel, or NULL */
    const char *performer;
    const char *title2;             /* In the second text channel */
    uint32_t index2;                /* Frames from the start of the track, or 0 */
} iso_track_t;

/** Writes the disc's data of one frame; returns its size. DSD frames are always full size. */
typedef size_t (*iso_frame_fn)(void *opaque, uint32_t frame, uint8_t *data);

typedef struct iso_area_s {
    int channels;                   /* 0 leaves the area out */
    frame_format_t format;
    const iso_track_t *tracks;
    int track_count;
    iso_frame_fn get_frame;
    void *opaque;
    uint32_t supplementary_size;    /* Bytes after the audio of each DST frame, all 0x5A */
} iso_area_t;

typedef struct iso_disc_s {
    const char *album_title;
    const char *album_artist;
    uint8_t charset;                /* Of the first text channel; the second is Shift-JIS */
    int text_channels;              /* 1 or 2 */
    uint16_t disc_number;           /* Of disc_count in the album */
    uint16_t disc_count;
    iso_area_t stereo;
    iso_area_t multichannel;
} iso_disc_t;

typedef struct iso_area_layout_s {
    uint32_t toc[2];                /* The two copies; 0 without the area */
    uint32_t audio_start;
    uint32_t audio_end;             /* Last sector */
    uint32_t total_frames;
} iso_area_layout_t;

typedef struct iso_image_s {
    uint8_t *data;
    uint32_t sectors;
    iso_area_layout_t stereo;
    iso_area_layout_t multichannel;
} iso_image_t;

/** Aborts the test program if memory runs out. Release the result with iso_free(). */
void iso_build(const iso_disc_t *disc, iso_image_t *image);
void iso_free(iso_image_t *image);

uint8_t *iso_sector(const iso_image_t *image, uint32_t lsn);

/** Sectors are stored with header and trailer bytes around the 2048 data bytes */
bool iso_write(const iso_image_t *image, const char *path, int header, int trailer);

/** Two tracks in a stereo area, filled by iso_pattern_frame() */
extern const iso_track_t iso_default_tracks[2];
void iso_default_disc(iso_disc_t *disc, frame_format_t stereo_format);

/** Frame data that is different for each frame; opaque points to an iso_area_t */
size_t iso_pattern_frame(void *opaque, uint32_t frame, uint8_t *data);

#ifdef __cplusplus
}
#endif

#endif /* TESTS_ISO_BUILDER_H */
