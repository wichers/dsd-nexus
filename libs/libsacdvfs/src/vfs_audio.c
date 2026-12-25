/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Decoded audio of one track, by frame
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

#include "sacd_id3.h"

#include "vfs_audio.h"

#include <libdst/decoder_batch.h>
#include <libsacd/sacd.h>
#include <libsautil/log.h>
#include <libsautil/macros.h>
#include <libsautil/mem.h>

#include <stdbool.h>
#include <string.h>

/*
 * A window of consecutive frames is read and decoded at once. It starts small, so
 * that a jump is answered quickly, and doubles while the track is read in order,
 * which keeps all threads of the pool busy. The DST decoder works on groups of up to
 * WINDOW_MIN frames.
 */
#define WINDOW_MIN 32u
#define WINDOW_MAX 256u

#define SILENCE 0x69

struct vfs_audio {
    vfs_audio_source_t source;
    sacd_t *reader;
    dst_batch_decoder_t *decoder;   /* NULL for plain DSD */
    size_t frame_size;
    bool damage_reported;

    uint32_t first;                 /* First frame in the window */
    uint32_t count;                 /* 0 if the window is empty */
    uint32_t span;                  /* Size wanted for the last window */

    uint32_t capacity;              /* Size of the buffers below, in frames */
    uint8_t *frames;                /* Decoded */
    uint8_t *packed;                /* As on the disc, one after the other */
    uint16_t packed_sizes[WINDOW_MAX];
    const uint8_t *inputs[WINDOW_MAX];
    size_t input_sizes[WINDOW_MAX];
    uint8_t *outputs[WINDOW_MAX];
    size_t output_sizes[WINDOW_MAX];
};

int vfs_audio_open(const vfs_audio_source_t *source, sa_tpool *pool, vfs_audio_t **audio)
{
    const channel_t type =
        source->area == SACD_VFS_AREA_MULTICHANNEL ? MULTI_CHANNEL : TWO_CHANNEL;
    vfs_audio_t *a = (vfs_audio_t *)sa_calloc(1, sizeof(*a));

    *audio = NULL;
    if (!a) {
        return SACD_VFS_ERROR_MEMORY;
    }
    a->source = *source;
    a->frame_size = (size_t)SACD_FRAME_SIZE_64 * source->channels;
    a->reader = sacd_create();
    if (!a->reader || sacd_init(a->reader, source->iso_path, 1, 1) != SACD_OK ||
        sacd_select_channel_type(a->reader, type) != SACD_OK) {
        vfs_audio_close(a);
        return SACD_VFS_ERROR_IO;
    }
    if (source->frame_format == SACD_VFS_FRAME_DST) {
        a->decoder = pool ? dst_batch_decoder_create_with_pool((int)source->channels, pool)
                          : dst_batch_decoder_create((int)source->channels, 1);
        if (!a->decoder) {
            vfs_audio_close(a);
            return SACD_VFS_ERROR_MEMORY;
        }
    }
    *audio = a;
    return SACD_VFS_OK;
}

void vfs_audio_close(vfs_audio_t *a)
{
    if (!a) {
        return;
    }
    dst_batch_decoder_destroy(a->decoder);
    sacd_destroy(a->reader);
    sa_free(a->frames);
    sa_free(a->packed);
    sa_free(a);
}

static bool reserve(vfs_audio_t *a, uint32_t count)
{
    uint8_t *frames;
    uint8_t *packed = NULL;

    if (count <= a->capacity) {
        return true;
    }
    frames = (uint8_t *)sa_malloc(count * a->frame_size);
    if (a->decoder) {
        /* A frame that DST could not shrink has one byte more than plain DSD */
        packed = (uint8_t *)sa_malloc(count * (a->frame_size + 1));
    }
    if (!frames || (a->decoder && !packed)) {
        sa_free(frames);
        sa_free(packed);
        return false;
    }
    sa_free(a->frames);
    sa_free(a->packed);
    a->frames = frames;
    a->packed = packed;
    a->capacity = count;
    return true;
}

static void set_damaged(vfs_audio_t *a, uint32_t index)
{
    memset(a->frames + index * a->frame_size, SILENCE, a->frame_size);
    if (!a->damage_reported) {
        a->damage_reported = true;
        sa_log(NULL, SA_LOG_WARNING,
               "vfs: damaged audio in track %d (%u channels) at frame %u, playing silence: %s\n",
               a->source.track_number, (unsigned)a->source.channels,
               (unsigned)(a->first + index), a->source.iso_path);
    }
}

/**
 * Read the frames of the window one after the other into data. Frames that can't be
 * read take no space and get size 0.
 */
static void read_frames(vfs_audio_t *a, uint8_t *data, bool keep_gaps)
{
    uint32_t done = 0;

    while (done < a->count) {
        uint32_t good = a->count - done;
        const int result = sacd_get_sound_data(a->reader, data,
                                               a->source.first_frame + a->first + done, &good,
                                               a->packed_sizes + done);

        if (result != SACD_OK && result != SACD_IO_ERROR) {
            good = 0;
        }
        for (uint32_t i = 0; i < good; i++) {
            data += a->packed_sizes[done++];
        }
        if (done < a->count) {
            a->packed_sizes[done++] = 0;
            data += keep_gaps ? a->frame_size : 0;
        }
    }
}

static void decode_frames(vfs_audio_t *a)
{
    const uint8_t *data = a->packed;
    uint32_t good = 0;

    for (uint32_t i = 0; i < a->count; i++) {
        if (a->packed_sizes[i] == 0) {
            set_damaged(a, i);
            continue;
        }
        a->inputs[good] = data;
        a->input_sizes[good] = a->packed_sizes[i];
        a->outputs[good] = a->frames + i * a->frame_size;
        a->output_sizes[good] = 0;
        good++;
        data += a->packed_sizes[i];
    }
    dst_batch_decode(a->decoder, a->inputs, a->input_sizes, a->outputs, a->output_sizes, good);
    for (uint32_t i = 0; i < good; i++) {
        if (a->output_sizes[i] != a->frame_size) {
            set_damaged(a, (uint32_t)((size_t)(a->outputs[i] - a->frames) / a->frame_size));
        }
    }
}

static bool load_window(vfs_audio_t *a, uint32_t frame)
{
    const bool in_order = a->count > 0 && frame == a->first + a->count;

    a->span = in_order ? SAMIN(a->span * 2, WINDOW_MAX) : WINDOW_MIN;
    a->first = frame - frame % WINDOW_MIN;
    a->count = 0;
    if (!reserve(a, a->span)) {
        a->span = WINDOW_MIN;
        if (!reserve(a, a->span)) {
            return false;
        }
    }
    a->count = SAMIN(a->span, a->source.frame_count - a->first);

    if (a->decoder) {
        read_frames(a, a->packed, false);
        decode_frames(a);
    } else {
        read_frames(a, a->frames, true);
        for (uint32_t i = 0; i < a->count; i++) {
            if (a->packed_sizes[i] != a->frame_size) {
                set_damaged(a, i);
            }
        }
    }
    return true;
}

const uint8_t *vfs_audio_get_frame(vfs_audio_t *a, uint32_t frame)
{
    if ((frame < a->first || frame - a->first >= a->count) && !load_window(a, frame)) {
        return NULL;
    }
    return a->frames + (frame - a->first) * a->frame_size;
}
