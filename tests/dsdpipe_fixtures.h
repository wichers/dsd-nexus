/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Input files and output readers for the libdsdpipe tests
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

#ifndef DSDPIPE_FIXTURES_H
#define DSDPIPE_FIXTURES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define DSD64_RATE   2822400u
#define FRAME_RATE   75u

/** Marker types of the DSDIFF specification */
#define MARK_TRACK_START 0
#define MARK_TRACK_STOP  1

typedef struct marker_s {
    uint16_t type;
    uint32_t sample;
} marker_t;

/** Description of a DSDIFF file; the bytes are built without libdsdiff */
typedef struct dff_spec_s {
    uint32_t sample_rate;
    uint16_t channels;
    bool dst;                       /**< Frames are DST frames, else raw DSD */
    const uint8_t *const *frames;
    const uint32_t *frame_sizes;
    uint32_t frame_count;
    const marker_t *markers;
    size_t marker_count;
} dff_spec_t;

/** Header fields and audio data of a WAV file */
typedef struct wav_file_s {
    uint32_t sample_rate;
    uint16_t channels;
    uint16_t bits;
    const uint8_t *data;            /**< Points into file */
    size_t size;
    uint8_t *file;
} wav_file_t;

/* Every test runs in an empty directory of its own */
int enter_test_dir(void **state);
int leave_test_dir(void **state);

size_t dsd_frame_bytes(uint32_t sample_rate, uint16_t channels);

/** Repeatable noise */
uint8_t *make_noise(size_t size, uint32_t seed);

/** Repeatable tone with the noise of a simple modulator, the same in every channel */
uint8_t *make_tone(uint32_t frames, uint16_t channels, double frequency, double amplitude);

/** Read a file; fails the test if that is not possible. Free with free(). */
uint8_t *read_file(const char *path, size_t *size);
/** Read a text file, without the carriage returns that it has on Windows. Free with free(). */
char *read_text(const char *path);
bool file_exists(const char *path);
void write_file(const char *path, const uint8_t *data, size_t size);

void write_dsf(const char *path, uint32_t sample_rate, uint16_t channels,
               const uint8_t *dsd, size_t size, const uint8_t *id3, size_t id3_size);

void write_dff(const char *path, const dff_spec_t *spec);

/** Write DSD data as a DSDIFF file, as DST frames that store it uncompressed if dst is set */
void write_dff_audio(const char *path, uint32_t sample_rate, uint16_t channels, bool dst,
                     const uint8_t *dsd, uint32_t frame_count,
                     const marker_t *markers, size_t marker_count);

/** Read the DSD audio of a DSF file in DSDIFF byte order. Free with free(). */
uint8_t *read_dsf(const char *path, size_t *size);

/** Content of the DSD chunk, or of all DST frames in a row. Free with free(). */
uint8_t *read_dff(const char *path, bool dst, size_t *size, uint32_t *frame_count);

wav_file_t read_wav(const char *path);
void free_wav(wav_file_t *wav);

#endif /* DSDPIPE_FIXTURES_H */
