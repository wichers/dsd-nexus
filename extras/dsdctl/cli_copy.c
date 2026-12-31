/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Copies a disc to an image, alone or while it is converted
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

#include "cli_copy.h"
#include "cli_common.h"

#include <stdint.h>
#include <stdio.h>

#include <libsautil/sa_path.h>
#include <libsautil/sa_threads.h>
#include <libsautil/time.h>

#define SECTOR_SIZE 2048
#define DISPLAY_INTERVAL_MS 250
#define SPEED_INTERVAL_MS 1000

/* ==========================================================================
 * Progress line
 * ========================================================================== */

typedef struct {
    uint64_t speed_time_ms;
    uint32_t speed_sectors;
    double speed_mbs;
} copy_speed_t;

static uint64_t now_ms(void)
{
    return (uint64_t)(sa_gettime_relative() / 1000);
}

/* A percentage below 0 leaves the conversion out */
static void print_progress(sacd_copy_t *copy, copy_speed_t *speed, float converted_percent)
{
    const uint64_t now = now_ms();
    uint32_t done = 0, total = 0;

    sacd_copy_get_progress(copy, &done, &total);
    if (total == 0) {
        return;
    }
    if (speed->speed_time_ms == 0) {
        speed->speed_time_ms = now;
        speed->speed_sectors = done;
    } else if (now - speed->speed_time_ms >= SPEED_INTERVAL_MS) {
        speed->speed_mbs = (double)(done - speed->speed_sectors) * SECTOR_SIZE /
                           (1024.0 * 1024.0) * 1000.0 / (double)(now - speed->speed_time_ms);
        speed->speed_time_ms = now;
        speed->speed_sectors = done;
    }

    printf("\rCopying: %3d%% @ %.2f MB/s", (int)((uint64_t)done * 100 / total), speed->speed_mbs);
    if (converted_percent >= 0) {
        printf("   Converting: %3d%%", (int)converted_percent);
    }
    fflush(stdout);
}

/* ==========================================================================
 * Copying
 * ========================================================================== */

sacd_copy_t *cli_copy_start(const char *source, const char *iso_path)
{
    uint32_t total_sectors = 0;
    sacd_copy_t *copy;
    sacd_t *disc;

    if (sa_same_file(source, iso_path)) {
        cli_error("Source and output are the same file");
        return NULL;
    }
    if (sa_path_exists(iso_path) && !sa_file_exists(iso_path)) {
        cli_error("Output is not a regular file: %s", iso_path);
        return NULL;
    }

    disc = sacd_create();
    if (!disc) {
        cli_error("Failed to create SACD reader");
        return NULL;
    }
    printf("Connecting and authenticating...\n");
    if (sacd_init(disc, source, 1, 1) != SACD_OK) {
        cli_error("Failed to initialize SACD reader for: %s", source);
        sacd_destroy(disc);
        return NULL;
    }
    sacd_get_total_sectors(disc, &total_sectors);
    printf("Disc:    %u sectors (%.1f MB)\n\n", total_sectors,
           (double)total_sectors * SECTOR_SIZE / (1024.0 * 1024.0));

    copy = sacd_copy_start(disc, iso_path);
    if (!copy) {
        cli_error("Out of memory");
    } else if (sacd_copy_wait(copy, 0) == SACD_COPY_FAILED) {
        cli_error("Failed to copy the disc: %s", sacd_copy_get_error(copy));
        sacd_copy_destroy(copy);
        copy = NULL;
    }
    return copy;
}

int cli_copy_finish(sacd_copy_t *copy, const char *iso_path, bool show_progress)
{
    copy_speed_t speed = {0};
    sacd_copy_state_t state;
    int ret = 1;

    while ((state = sacd_copy_wait(copy, DISPLAY_INTERVAL_MS)) == SACD_COPY_RUNNING) {
        if (cli_is_interrupted()) {
            sacd_copy_cancel(copy);
        }
        if (show_progress) {
            print_progress(copy, &speed, -1);
        }
    }
    if (show_progress) {
        cli_progress_clear();
    }

    switch (state) {
    case SACD_COPY_COMPLETE:
        printf("Disc copied: %s\n", iso_path);
        ret = 0;
        break;
    case SACD_COPY_FAILED:
        cli_error("Failed to copy the disc: %s", sacd_copy_get_error(copy));
        break;
    default:
        printf("Copy cancelled.\n");
        break;
    }
    sacd_copy_destroy(copy);
    return ret;
}

/* ==========================================================================
 * Converting at the same time
 * ========================================================================== */

typedef struct {
    dsdpipe_t *pipe;
    mtx_t mutex;
    cnd_t finished;
    /* Guarded by the mutex */
    bool is_finished;
    int result;
    float percent;
    uint64_t bytes_written;
} pipe_run_t;

static int store_progress(const dsdpipe_progress_t *progress, void *userdata)
{
    pipe_run_t *run = (pipe_run_t *)userdata;

    mtx_lock(&run->mutex);
    run->percent = progress->total_percent;
    run->bytes_written = progress->bytes_written;
    mtx_unlock(&run->mutex);
    return cli_is_interrupted();
}

static int run_pipe(void *arg)
{
    pipe_run_t *run = (pipe_run_t *)arg;
    const int result = dsdpipe_run(run->pipe);

    mtx_lock(&run->mutex);
    run->result = result;
    run->is_finished = true;
    cnd_signal(&run->finished);
    mtx_unlock(&run->mutex);
    return 0;
}

int cli_copy_run_pipe(sacd_copy_t *copy, dsdpipe_t *pipe, bool show_progress,
                      uint64_t *bytes_written)
{
    pipe_run_t run = {.pipe = pipe};
    copy_speed_t speed = {0};
    thrd_t thread;

    mtx_init(&run.mutex, mtx_plain);
    cnd_init(&run.finished);
    dsdpipe_set_progress_callback(pipe, store_progress, &run);

    /* The pipeline reports nothing while it waits for the copy, so it does not draw the line */
    if (thrd_create(&thread, run_pipe, &run) != thrd_success) {
        run.result = DSDPIPE_ERROR_OUT_OF_MEMORY;
    } else {
        mtx_lock(&run.mutex);
        while (!run.is_finished) {
            struct timespec until;

            timespec_get(&until, TIME_UTC);
            until.tv_nsec += DISPLAY_INTERVAL_MS * 1000000L;
            if (until.tv_nsec >= 1000000000L) {
                until.tv_nsec -= 1000000000L;
                until.tv_sec++;
            }
            cnd_timedwait(&run.finished, &run.mutex, &until);
            if (show_progress) {
                const float percent = run.percent;

                mtx_unlock(&run.mutex);
                print_progress(copy, &speed, percent);
                mtx_lock(&run.mutex);
            }
        }
        mtx_unlock(&run.mutex);
        thrd_join(thread, NULL);
    }

    *bytes_written = run.bytes_written;
    dsdpipe_set_progress_callback(pipe, NULL, NULL);
    cnd_destroy(&run.finished);
    mtx_destroy(&run.mutex);
    return run.result;
}
