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

#include "vfs_audio.h"

#include "vfs_disc.h"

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
 *
 * The window before the last one is kept as well. A DSF block group can hold the end of
 * one window and the start of the next for every channel in turn, and the kernel can
 * swap reads that follow each other. Neither may decode a window again.
 */
#define WINDOW_MIN 32u
#define WINDOW_MAX 512u

#define SILENCE 0x69

typedef struct {
    uint32_t first;                 /* First frame in the window */
    uint32_t count;                 /* 0 if the window is empty */
    uint32_t capacity;              /* Size of frames, in frames */
    uint8_t *frames;                /* Decoded */
} window_t;

struct vfs_audio {
    vfs_audio_source_t source;
    sacd_t *reader;
    dst_batch_decoder_t *decoder;   /* NULL for plain DSD */
    size_t frame_size;
    bool damage_reported;

    window_t windows[2];
    uint32_t last;                  /* Index of the window that was loaded last */
    uint32_t span;                  /* Size wanted for that window */

    uint32_t area_frames;           /* The disc has no audio behind these */
    uint32_t packed_capacity;       /* Size of packed, in frames */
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
    int result;

    *audio = NULL;
    if (!a) {
        return SACD_VFS_ERROR_MEMORY;
    }
    a->source = *source;
    a->frame_size = (size_t)SACD_FRAME_SIZE_64 * source->channels;
    a->reader = sacd_create();
    result = a->reader ? sacd_init(a->reader, source->iso_path, 1, 1)
                       : SACD_MEMORY_ALLOCATION_ERROR;
    if (result == SACD_OK) {
        result = sacd_select_channel_type(a->reader, type);
    }
    if (result == SACD_OK) {
        result = sacd_get_total_area_play_time(a->reader, &a->area_frames);
    }
    if (result != SACD_OK) {
        vfs_audio_close(a);
        return vfs_error_from_sacd(result);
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
    sa_free(a->windows[0].frames);
    sa_free(a->windows[1].frames);
    sa_free(a->packed);
    sa_free(a);
}

/** Make room for count frames. The contents of the buffers are lost if they grow. */
static bool reserve(vfs_audio_t *a, window_t *w, uint32_t count)
{
    if (count > w->capacity) {
        sa_free(w->frames);
        w->frames = (uint8_t *)sa_malloc(count * a->frame_size);
        w->capacity = w->frames ? count : 0;
    }
    if (a->decoder && count > a->packed_capacity) {
        /* A frame that DST could not shrink has one byte more than plain DSD */
        sa_free(a->packed);
        a->packed = (uint8_t *)sa_malloc(count * (a->frame_size + 1));
        a->packed_capacity = a->packed ? count : 0;
    }
    return w->capacity >= count && (!a->decoder || a->packed_capacity >= count);
}

static void set_damaged(vfs_audio_t *a, window_t *w, uint32_t index)
{
    memset(w->frames + index * a->frame_size, SILENCE, a->frame_size);
    if (!a->damage_reported) {
        a->damage_reported = true;
        sa_log(NULL, SA_LOG_WARNING,
               "vfs: damaged audio in track %d (%u channels) at frame %u, playing silence: %s\n",
               a->source.track_number, (unsigned)a->source.channels,
               (unsigned)(w->first + index), a->source.iso_path);
    }
}

/**
 * Read the frames of the window one after the other into data. Frames that can't be
 * read take no space and get size 0.
 */
static void read_frames(vfs_audio_t *a, const window_t *w, uint8_t *data, bool keep_gaps)
{
    uint32_t done = 0;

    while (done < w->count) {
        const uint32_t frame = a->source.first_frame + w->first + done;
        uint32_t good = 0;

        /* A track can be longer than its area on a damaged disc */
        if (frame < a->area_frames) {
            good = SAMIN(w->count - done, a->area_frames - frame);
            sacd_get_sound_data(a->reader, data, frame, &good, a->packed_sizes + done);
        }
        for (uint32_t i = 0; i < good; i++) {
            data += a->packed_sizes[done++];
        }
        if (done < w->count) {
            a->packed_sizes[done++] = 0;
            data += keep_gaps ? a->frame_size : 0;
        }
    }
}

static void decode_frames(vfs_audio_t *a, window_t *w)
{
    const uint8_t *data = a->packed;
    uint32_t good = 0;

    for (uint32_t i = 0; i < w->count; i++) {
        if (a->packed_sizes[i] == 0) {
            set_damaged(a, w, i);
            continue;
        }
        a->inputs[good] = data;
        a->input_sizes[good] = a->packed_sizes[i];
        a->outputs[good] = w->frames + i * a->frame_size;
        a->output_sizes[good] = 0;
        good++;
        data += a->packed_sizes[i];
    }
    dst_batch_decode(a->decoder, a->inputs, a->input_sizes, a->outputs, a->output_sizes, good);
    for (uint32_t i = 0; i < good; i++) {
        if (a->output_sizes[i] != a->frame_size) {
            set_damaged(a, w, (uint32_t)((size_t)(a->outputs[i] - w->frames) / a->frame_size));
        }
    }
}

/** Load the window with a frame in place of the older one. */
static window_t *load_window(vfs_audio_t *a, uint32_t frame)
{
    const window_t *last = &a->windows[a->last];
    window_t *w = &a->windows[!a->last];
    const bool in_order = last->count > 0 && frame == last->first + last->count;

    a->span = in_order ? SAMIN(a->span * 2, WINDOW_MAX) : WINDOW_MIN;
    w->count = 0;
    if (!reserve(a, w, a->span)) {
        a->span = WINDOW_MIN;
        if (!reserve(a, w, a->span)) {
            return NULL;
        }
    }
    w->first = frame - frame % WINDOW_MIN;
    w->count = SAMIN(a->span, a->source.frame_count - w->first);
    a->last = !a->last;

    if (a->decoder) {
        read_frames(a, w, a->packed, false);
        decode_frames(a, w);
    } else {
        read_frames(a, w, w->frames, true);
        for (uint32_t i = 0; i < w->count; i++) {
            if (a->packed_sizes[i] != a->frame_size) {
                set_damaged(a, w, i);
            }
        }
    }
    return w;
}

const uint8_t *vfs_audio_get_frame(vfs_audio_t *a, uint32_t frame)
{
    window_t *w = NULL;

    for (int i = 0; i < 2 && !w; i++) {
        if (frame >= a->windows[i].first && frame - a->windows[i].first < a->windows[i].count) {
            w = &a->windows[i];
        }
    }
    if (!w) {
        w = load_window(a, frame);
    }
    return w ? w->frames + (frame - w->first) * a->frame_size : NULL;
}
