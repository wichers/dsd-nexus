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
 * @file sacd_copy.c
 * @brief Copies a disc to an image that can be read while it is written
 *
 * One thread reads the disc from start to end. Inputs read from the unfinished image and wait for
 * sectors that are not copied yet.
 */

#include <libsacd/sacd.h>

#include <inttypes.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include <libsautil/compat.h>
#include <libsautil/log.h>
#include <libsautil/macros.h>
#include <libsautil/mem.h>
#include <libsautil/sa_threads.h>
#include <libsautil/sastring.h>
#include <libsautil/time.h>

#include "sacd_input.h"
#include "sacd_internal.h"

#define SECTORS_PER_READ 256

/* How soon a waiting read notices sacd_copy_cancel() and the interrupt function */
#define WAIT_INTERVAL_MS 50

/*
 * A TOC that is read before the copy gets there: opening the image needs the TOC of the
 * multi-channel area, which is behind all stereo audio. It is kept in memory, because Windows
 * fills the gap when a file is written far behind its end.
 */
typedef struct {
    uint32_t first;
    uint32_t count;
    uint8_t *data;
} early_sectors_t;

struct sacd_copy_s {
    sacd_t *disc;               /* Only used by the thread once that runs */
    char *iso_path;
    char *part_path;
    uint32_t total_sectors;
    int64_t start_us;
    early_sectors_t early[4];
    atomic_bool cancelled;
    bool has_thread;
    thrd_t thread;

    mtx_t mutex;
    cnd_t changed;
    /* Guarded by the mutex, as is the position in the file */
    FILE *file;                 /* Shared, because Windows does not rename a file that is open */
    unsigned int input_count;
    uint32_t sectors_done;
    sacd_copy_state_t state;
    char error[256];            /* Does not change after the state has become SACD_COPY_FAILED */
};

typedef struct {
    sacd_input_t base;
    sacd_copy_t *copy;
} copy_input_t;

static void set_error(sacd_copy_t *copy, const char *format, ...)
{
    va_list args;

    va_start(args, format);
    vsnprintf(copy->error, sizeof(copy->error), format, args);
    va_end(args);
}

static void log_end(const sacd_copy_t *copy, sacd_copy_state_t state)
{
    const double seconds = (double)(sa_gettime_relative() - copy->start_us) / 1000000.0;
    const char *result = state == SACD_COPY_COMPLETE ? "complete"
                         : state == SACD_COPY_CANCELLED ? "cancelled" : copy->error;

    sa_log(NULL, SA_LOG_VERBOSE, "sacd: copy ended after %.1f s: %s\n", seconds, result);
}

/*
 * Whoever waits for the end can rely on it that the disc is closed and that the image has its
 * name or is gone. Inputs see all of this at once.
 */
static void end_copy(sacd_copy_t *copy, sacd_copy_state_t state)
{
    sacd_destroy(copy->disc);
    copy->disc = NULL;

    mtx_lock(&copy->mutex);
    if (copy->file) {
        /* Inputs open the image again when they need it */
        const bool closed = fclose(copy->file) == 0;

        copy->file = NULL;
        if (state == SACD_COPY_COMPLETE &&
            (!closed || sa_rename(copy->part_path, copy->iso_path) != 0)) {
            set_error(copy, "Cannot create \"%s\"", copy->iso_path);
            state = SACD_COPY_FAILED;
        }
        if (state != SACD_COPY_COMPLETE) {
            sa_unlink(copy->part_path);
        }
    }
    copy->state = state;
    cnd_broadcast(&copy->changed);
    mtx_unlock(&copy->mutex);
    log_end(copy, state);
}

/* === Copying === */

static bool write_sectors(sacd_copy_t *copy, const uint8_t *data, uint32_t count)
{
    bool written;

    mtx_lock(&copy->mutex);
    written = sa_fseek64(copy->file, (int64_t)copy->sectors_done * SACD_LSN_SIZE, SEEK_SET) == 0 &&
              fwrite(data, SACD_LSN_SIZE, count, copy->file) == count;
    if (written) {
        copy->sectors_done += count;
        cnd_broadcast(&copy->changed);
    }
    mtx_unlock(&copy->mutex);
    return written;
}

static sacd_copy_state_t copy_disc(sacd_copy_t *copy, uint8_t *buffer)
{
    uint32_t lsn = 0;

    while (lsn < copy->total_sectors) {
        const uint32_t count = SAMIN(copy->total_sectors - lsn, SECTORS_PER_READ);
        uint32_t sectors_read = 0;

        if (atomic_load(&copy->cancelled)) {
            return SACD_COPY_CANCELLED;
        }
        if (sacd_read_raw_sectors(copy->disc, lsn, count, buffer, &sectors_read) != SACD_OK ||
            sectors_read == 0) {
            set_error(copy, "Read error at sector %" PRIu32, lsn);
            return SACD_COPY_FAILED;
        }
        if (!write_sectors(copy, buffer, sectors_read)) {
            set_error(copy, "Write error at sector %" PRIu32, lsn);
            return SACD_COPY_FAILED;
        }
        lsn += sectors_read;
    }
    return SACD_COPY_COMPLETE;
}

static int copy_thread(void *arg)
{
    sacd_copy_t *copy = (sacd_copy_t *)arg;
    uint8_t *buffer = (uint8_t *)sa_malloc((size_t)SECTORS_PER_READ * SACD_LSN_SIZE);
    sacd_copy_state_t state = SACD_COPY_FAILED;

    if (buffer) {
        state = copy_disc(copy, buffer);
    } else {
        set_error(copy, "Out of memory");
    }
    sa_free(buffer);
    end_copy(copy, state);
    return 0;
}

/* A TOC that cannot be read here fails the copy when that gets there */
static void read_early_sectors(sacd_copy_t *copy)
{
    early_sectors_t *early = copy->early;

    for (unsigned int i = 0; i < 4; i++) {
        uint32_t first = 0, sectors_read = 0;
        const uint32_t count = sacd_find_area_toc(copy->disc, i < 2 ? TWO_CHANNEL : MULTI_CHANNEL,
                                                  i % 2, &first);

        if (count == 0 || first >= copy->total_sectors || count > copy->total_sectors - first) {
            continue;
        }
        early->data = (uint8_t *)sa_malloc((size_t)count * SACD_LSN_SIZE);
        if (early->data && sacd_read_raw_sectors(copy->disc, first, count, early->data,
                                                 &sectors_read) == SACD_OK &&
            sectors_read == count) {
            early->first = first;
            early->count = count;
            early++;
        } else {
            sa_free(early->data);
            early->data = NULL;
        }
    }
}

static bool prepare_copy(sacd_copy_t *copy, const char *iso_path)
{
    copy->iso_path = iso_path ? sa_strdup(iso_path) : NULL;
    copy->part_path = iso_path ? sa_asprintf("%s.part", iso_path) : NULL;
    if (!copy->iso_path || !copy->part_path) {
        set_error(copy, "Out of memory");
        return false;
    }
    if (sacd_get_total_sectors(copy->disc, &copy->total_sectors) != SACD_OK ||
        copy->total_sectors == 0) {
        set_error(copy, "The size of the disc cannot be read");
        return false;
    }
    copy->file = sa_fopen(copy->part_path, "w+b");
    if (!copy->file) {
        set_error(copy, "Cannot create \"%s\"", copy->part_path);
        return false;
    }
    /* Every read and write is large, and an error is known at once */
    setvbuf(copy->file, NULL, _IONBF, 0);

    sa_log(NULL, SA_LOG_VERBOSE, "sacd: copying %" PRIu32 " sectors to %s\n", copy->total_sectors,
           iso_path);
    read_early_sectors(copy);
    copy->has_thread = thrd_create(&copy->thread, copy_thread, copy) == thrd_success;
    if (!copy->has_thread) {
        set_error(copy, "Cannot start a thread");
    }
    return copy->has_thread;
}

sacd_copy_t *sacd_copy_start(sacd_t *disc, const char *iso_path)
{
    sacd_copy_t *copy = (sacd_copy_t *)sa_calloc(1, sizeof(*copy));

    if (!copy) {
        sacd_destroy(disc);
        return NULL;
    }
    copy->disc = disc;
    copy->state = SACD_COPY_RUNNING;
    copy->start_us = sa_gettime_relative();
    atomic_init(&copy->cancelled, false);
    mtx_init(&copy->mutex, mtx_plain);
    cnd_init(&copy->changed);
    if (!prepare_copy(copy, iso_path)) {
        end_copy(copy, SACD_COPY_FAILED);
    }
    return copy;
}

/* === State === */

/* Waits with the mutex held, until something changed or the time is over */
static void wait_for_change(sacd_copy_t *copy, uint32_t timeout_ms)
{
    struct timespec until;

    timespec_get(&until, TIME_UTC);
    until.tv_sec += timeout_ms / 1000;
    until.tv_nsec += (long)(timeout_ms % 1000) * 1000000;
    if (until.tv_nsec >= 1000000000) {
        until.tv_nsec -= 1000000000;
        until.tv_sec++;
    }
    cnd_timedwait(&copy->changed, &copy->mutex, &until);
}

sacd_copy_state_t sacd_copy_wait(sacd_copy_t *copy, uint32_t timeout_ms)
{
    const int64_t end = sa_gettime_relative() + (int64_t)timeout_ms * 1000;
    sacd_copy_state_t state;

    mtx_lock(&copy->mutex);
    while (copy->state == SACD_COPY_RUNNING) {
        const int64_t left = end - sa_gettime_relative();

        if (left <= 0) {
            break;
        }
        wait_for_change(copy, (uint32_t)(left / 1000) + 1);
    }
    state = copy->state;
    mtx_unlock(&copy->mutex);
    return state;
}

void sacd_copy_get_progress(sacd_copy_t *copy, uint32_t *sectors_done, uint32_t *total_sectors)
{
    mtx_lock(&copy->mutex);
    *sectors_done = copy->sectors_done;
    mtx_unlock(&copy->mutex);
    *total_sectors = copy->total_sectors;
}

const char *sacd_copy_get_error(sacd_copy_t *copy)
{
    return sacd_copy_wait(copy, 0) == SACD_COPY_FAILED ? copy->error : "";
}

void sacd_copy_cancel(sacd_copy_t *copy)
{
    atomic_store(&copy->cancelled, true);
}

void sacd_copy_destroy(sacd_copy_t *copy)
{
    if (!copy) {
        return;
    }

    sacd_copy_cancel(copy);
    if (copy->has_thread) {
        thrd_join(copy->thread, NULL);
    }
    for (unsigned int i = 0; i < sizeof(copy->early) / sizeof(copy->early[0]); i++) {
        sa_free(copy->early[i].data);
    }
    cnd_destroy(&copy->changed);
    mtx_destroy(&copy->mutex);
    sa_free(copy->part_path);
    sa_free(copy->iso_path);
    sa_free(copy);
}

/* === Reading the image === */

static const uint8_t *find_early_sectors(const sacd_copy_t *copy, uint32_t first, uint32_t count)
{
    for (unsigned int i = 0; i < sizeof(copy->early) / sizeof(copy->early[0]); i++) {
        const early_sectors_t *early = &copy->early[i];

        if (first >= early->first && count <= early->count &&
            first - early->first <= early->count - count) {
            return early->data + (size_t)(first - early->first) * SACD_LSN_SIZE;
        }
    }
    return NULL;
}

/* With the mutex held, until the sectors before end can be read from the image */
static int wait_for_sectors(copy_input_t *self, uint32_t end)
{
    sacd_copy_t *copy = self->copy;

    while (copy->state == SACD_COPY_RUNNING && copy->sectors_done < end) {
        if (atomic_load(&copy->cancelled)) {
            return SACD_INPUT_ERR_LOST;
        }
        if (self->base.interrupted && self->base.interrupted(self->base.interrupt_arg)) {
            return SACD_INPUT_ERR_INTERRUPTED;
        }
        wait_for_change(copy, WAIT_INTERVAL_MS);
    }
    return copy->state == SACD_COPY_COMPLETE || copy->state == SACD_COPY_RUNNING
               ? SACD_INPUT_OK : SACD_INPUT_ERR_LOST;
}

static int copy_read_sectors(sacd_input_t *input, uint32_t sector_pos, uint32_t sector_count,
                             uint8_t *buffer, uint32_t *sectors_read)
{
    copy_input_t *self = (copy_input_t *)input;
    sacd_copy_t *copy = self->copy;
    const uint8_t *early;
    int ret;

    if (sector_pos >= copy->total_sectors || sector_count > copy->total_sectors - sector_pos) {
        return SACD_INPUT_ERR_READ_FAILED;
    }

    early = find_early_sectors(copy, sector_pos, sector_count);
    if (early) {
        memcpy(buffer, early, (size_t)sector_count * SACD_LSN_SIZE);
        *sectors_read = sector_count;
        return SACD_INPUT_OK;
    }

    mtx_lock(&copy->mutex);
    ret = wait_for_sectors(self, sector_pos + sector_count);
    if (ret == SACD_INPUT_OK) {
        if (!copy->file) {
            copy->file = sa_fopen(copy->iso_path, "rb");
        }
        if (!copy->file) {
            ret = SACD_INPUT_ERR_LOST;
        } else {
            if (sa_fseek64(copy->file, (int64_t)sector_pos * SACD_LSN_SIZE, SEEK_SET) == 0) {
                *sectors_read = (uint32_t)fread(buffer, SACD_LSN_SIZE, sector_count, copy->file);
            }
            ret = *sectors_read == sector_count ? SACD_INPUT_OK : SACD_INPUT_ERR_READ_FAILED;
        }
    }
    mtx_unlock(&copy->mutex);
    return ret;
}

static uint32_t copy_total_sectors(sacd_input_t *input)
{
    return ((copy_input_t *)input)->copy->total_sectors;
}

static void copy_close(sacd_input_t *input)
{
    copy_input_t *self = (copy_input_t *)input;
    sacd_copy_t *copy = self->copy;

    mtx_lock(&copy->mutex);
    copy->input_count--;
    if (copy->input_count == 0 && copy->state == SACD_COPY_COMPLETE && copy->file) {
        fclose(copy->file);
        copy->file = NULL;
    }
    mtx_unlock(&copy->mutex);
    sa_free(self);
}

static const sacd_input_ops_t copy_input_ops = {
    .close = copy_close,
    .read_sectors = copy_read_sectors,
    .total_sectors = copy_total_sectors,
};

sacd_input_t *sacd_copy_open_input(sacd_copy_t *copy)
{
    copy_input_t *self = (copy_input_t *)sa_calloc(1, sizeof(*self));

    if (!self) {
        return NULL;
    }
    self->base.ops = &copy_input_ops;
    self->copy = copy;
    mtx_lock(&copy->mutex);
    copy->input_count++;
    mtx_unlock(&copy->mutex);
    return &self->base;
}
