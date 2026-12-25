/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Speed of the overlay without a mount: bench_overlay <source_dir> [tracks]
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

#include <libsacdvfs/sacd_overlay.h>
#include <libsautil/log.h>
#include <libsautil/mem.h>
#include <libsautil/sastring.h>
#include <libsautil/time.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BLOCK_SIZE (128 * 1024)
#define SEEKS_PER_TRACK 8
#define SEQUENTIAL_BYTES (64 * 1024 * 1024)

typedef struct {
    sacd_overlay_ctx_t *overlay;
    const char *parent;
    char **files;
    size_t file_count;
    size_t entry_count;
} walk_t;

static double now_ms(void)
{
    return (double)sa_gettime_relative() / 1000.0;
}

static void walk_directory(walk_t *walk, const char *path);

static int walk_entry(const sacd_overlay_entry_t *listed, void *userdata)
{
    walk_t *walk = (walk_t *)userdata;
    sacd_overlay_entry_t entry;
    char *path = sa_asprintf("%s/%s", walk->parent, listed->name);

    if (!path) {
        return 1;
    }
    walk->entry_count++;
    if (sacd_overlay_stat(walk->overlay, path, &entry) != SACD_OVERLAY_OK) {
        fprintf(stderr, "%s: listed but not found\n", path);
    } else if (entry.type != SACD_OVERLAY_ENTRY_FILE) {
        walk_directory(walk, path);
    } else if (entry.source == SACD_OVERLAY_SOURCE_VIRTUAL) {
        char **files = (char **)sa_realloc(walk->files,
                                           (walk->file_count + 1) * sizeof(*files));

        if (files) {
            walk->files = files;
            walk->files[walk->file_count++] = path;
            return 0;
        }
    }
    sa_free(path);
    return 0;
}

static void walk_directory(walk_t *walk, const char *path)
{
    const char *parent = walk->parent;

    walk->parent = path;
    sacd_overlay_readdir(walk->overlay, *path ? path : "/", walk_entry, walk);
    walk->parent = parent;
}

static int compare_doubles(const void *a, const void *b)
{
    const double x = *(const double *)a, y = *(const double *)b;

    return (x > y) - (x < y);
}

static void print_latency(const char *name, double *times, size_t count)
{
    if (count == 0) {
        return;
    }
    qsort(times, count, sizeof(*times), compare_doubles);
    printf("%-22s median %7.2f ms   p90 %7.2f ms   max %7.2f ms   (%zu)\n", name,
           times[count / 2], times[count * 9 / 10], times[count - 1], count);
}

static void measure_files(const walk_t *walk, size_t track_count, uint8_t *buffer)
{
    double *open_times = (double *)sa_calloc(track_count, sizeof(double));
    double *seek_times = (double *)sa_calloc(track_count * SEEKS_PER_TRACK, sizeof(double));
    size_t opened = 0, seeks = 0, i;
    uint64_t sequential_bytes = 0;
    double sequential_ms = 0;

    srand(1);
    for (i = 0; open_times && seek_times && i < track_count; i++) {
        const char *path = walk->files[i * walk->file_count / track_count];
        sacd_overlay_file_t *file = NULL;
        sacd_overlay_entry_t entry;
        uint64_t offset;
        size_t bytes;
        double start = now_ms();
        int s;

        if (sacd_overlay_open(walk->overlay, path, SACD_OVERLAY_OPEN_READ, &file) !=
            SACD_OVERLAY_OK) {
            fprintf(stderr, "%s: cannot be opened\n", path);
            continue;
        }
        sacd_overlay_fstat(file, &entry);
        sacd_overlay_read(file, buffer, BLOCK_SIZE, 0, &bytes);
        sacd_overlay_read(file, buffer, BLOCK_SIZE,
                          entry.size > BLOCK_SIZE ? entry.size - BLOCK_SIZE : 0, &bytes);
        open_times[opened++] = now_ms() - start;

        for (s = 0; s < SEEKS_PER_TRACK; s++) {
            offset = (uint64_t)((double)rand() / RAND_MAX * (double)entry.size);
            start = now_ms();
            sacd_overlay_read(file, buffer, 65536, offset, &bytes);
            seek_times[seeks++] = now_ms() - start;
        }

        start = now_ms();
        for (offset = 0; offset < SEQUENTIAL_BYTES; offset += bytes) {
            if (sacd_overlay_read(file, buffer, BLOCK_SIZE, offset, &bytes) != SACD_OVERLAY_OK ||
                bytes == 0) {
                break;
            }
        }
        sequential_ms += now_ms() - start;
        sequential_bytes += offset;
        sacd_overlay_close(file);
    }

    print_latency("open, start and end", open_times, opened);
    print_latency("seek and read 64 KiB", seek_times, seeks);
    if (sequential_ms > 0) {
        printf("%-22s %.1f MB/s\n", "sequential",
               (double)sequential_bytes / sequential_ms / 1000.0);
    }
    sa_free(open_times);
    sa_free(seek_times);
}

int main(int argc, char *argv[])
{
    walk_t walk = {0};
    sacd_overlay_config_t config;
    uint8_t *buffer = (uint8_t *)sa_malloc(BLOCK_SIZE);
    size_t track_count = argc > 2 ? (size_t)strtoul(argv[2], NULL, 10) : 16;
    size_t i;
    int pass;

    if (argc < 2 || !buffer) {
        fprintf(stderr, "Usage: %s <source_dir> [tracks]\n", argv[0]);
        sa_free(buffer);
        return 1;
    }
    sa_log_set_level(SA_LOG_WARNING);
    sacd_overlay_config_init(&config);
    config.source_dir = argv[1];
    walk.overlay = sacd_overlay_create(&config);
    if (!walk.overlay) {
        fprintf(stderr, "%s: cannot be opened\n", argv[1]);
        sa_free(buffer);
        return 1;
    }

    for (pass = 0; pass < 2; pass++) {
        const double start = now_ms();

        for (i = 0; i < walk.file_count; i++) {
            sa_free(walk.files[i]);
        }
        walk.file_count = 0;
        walk.entry_count = 0;
        walk_directory(&walk, "");
        printf("%-22s %.0f ms, %zu entries, %zu tracks\n",
               pass == 0 ? "first walk with stat" : "second walk", now_ms() - start,
               walk.entry_count, walk.file_count);
    }
    if (track_count > walk.file_count) {
        track_count = walk.file_count;
    }
    if (track_count > 0) {
        measure_files(&walk, track_count, buffer);
    }

    sacd_overlay_destroy(walk.overlay);
    for (i = 0; i < walk.file_count; i++) {
        sa_free(walk.files[i]);
    }
    sa_free(walk.files);
    sa_free(buffer);
    return 0;
}
