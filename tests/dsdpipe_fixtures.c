/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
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

/* nftw() */
#define _XOPEN_SOURCE 700

#include "dsdpipe_fixtures.h"

#include <libdsf/dsf.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <setjmp.h>
#include <cmocka.h>

#ifdef _WIN32
#include <direct.h>
#include <io.h>
#define chdir _chdir
#define mkdir(path, mode) _mkdir(path)
#define rmdir _rmdir
#else
#include <ftw.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#define TEST_DIR "dsdpipe_test_dir"

/* =============================================================================
 * Test directory
 * ===========================================================================*/

#ifdef _WIN32
static void remove_tree(const char *path)
{
    char command[256];
    snprintf(command, sizeof(command), "rmdir /s /q %s 2>nul", path);
    (void)system(command);
}
#else
static int remove_entry(const char *path, const struct stat *st, int type, struct FTW *ftw)
{
    (void)st;
    (void)type;
    (void)ftw;
    return remove(path);
}

static void remove_tree(const char *path)
{
    (void)nftw(path, remove_entry, 16, FTW_DEPTH | FTW_PHYS);
}
#endif

int enter_test_dir(void **state)
{
    (void)state;
    remove_tree(TEST_DIR);
    return (mkdir(TEST_DIR, 0755) == 0 && chdir(TEST_DIR) == 0) ? 0 : -1;
}

int leave_test_dir(void **state)
{
    (void)state;
    if (chdir("..") != 0) {
        return -1;
    }
    remove_tree(TEST_DIR);
    return 0;
}

/* =============================================================================
 * Data and plain files
 * ===========================================================================*/

size_t dsd_frame_bytes(uint32_t sample_rate, uint16_t channels)
{
    return (size_t)sample_rate / FRAME_RATE / 8 * channels;
}

uint8_t *make_noise(size_t size, uint32_t seed)
{
    uint8_t *data = malloc(size);
    assert_non_null(data);
    uint32_t x = seed * 2654435761u + 1;
    for (size_t i = 0; i < size; i++) {
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        data[i] = (uint8_t)x;
    }
    return data;
}

uint8_t *make_tone(uint32_t frames, uint16_t channels, double frequency, double amplitude)
{
    const size_t bytes = frames * dsd_frame_bytes(DSD64_RATE, 1);
    uint8_t *dsd = malloc(bytes * channels);
    double first = 0.0;
    double second = 0.0;
    double out = 0.0;

    assert_non_null(dsd);
    for (size_t i = 0; i < bytes; i++) {
        uint8_t bits = 0;
        for (int bit = 0; bit < 8; bit++) {
            const double time = (double)(8 * i + bit) / DSD64_RATE;
            first += amplitude * sin(2.0 * 3.14159265358979323846 * frequency * time) - out;
            second += first - out;
            out = second >= 0.0 ? 1.0 : -1.0;
            bits = (uint8_t)(bits << 1 | (out > 0.0));
        }
        memset(dsd + i * channels, bits, channels);
    }
    return dsd;
}

uint8_t *read_file(const char *path, size_t *size)
{
    FILE *file = fopen(path, "rb");
    if (!file) {
        fail_msg("Cannot open %s", path);
    }
    assert_int_equal(fseek(file, 0, SEEK_END), 0);
    long length = ftell(file);
    assert_true(length >= 0);
    rewind(file);

    uint8_t *data = malloc((size_t)length + 1);
    assert_non_null(data);
    assert_int_equal(fread(data, 1, (size_t)length, file), length);
    fclose(file);
    data[length] = 0;
    *size = (size_t)length;
    return data;
}

char *read_text(const char *path)
{
    size_t size;
    size_t length = 0;
    uint8_t *data = read_file(path, &size);
    char *text = malloc(size + 1);

    assert_non_null(text);
    for (size_t i = 0; i < size; i++) {
        if (data[i] != '\r') {
            text[length++] = (char)data[i];
        }
    }
    text[length] = '\0';
    free(data);
    return text;
}

bool file_exists(const char *path)
{
    FILE *file = fopen(path, "rb");
    if (file) {
        fclose(file);
    }
    return file != NULL;
}

void write_file(const char *path, const uint8_t *data, size_t size)
{
    FILE *file = fopen(path, "wb");
    assert_non_null(file);
    assert_int_equal(fwrite(data, 1, size, file), size);
    assert_int_equal(fclose(file), 0);
}

/* =============================================================================
 * DSF
 * ===========================================================================*/

void write_dsf(const char *path, uint32_t sample_rate, uint16_t channels,
               const uint8_t *dsd, size_t size, const uint8_t *id3, size_t id3_size)
{
    static const uint32_t channel_types[] = {
        0, DSF_CHANNEL_TYPE_MONO, DSF_CHANNEL_TYPE_STEREO, DSF_CHANNEL_TYPE_3_CHANNELS,
        DSF_CHANNEL_TYPE_QUAD, DSF_CHANNEL_TYPE_5_CHANNELS, DSF_CHANNEL_TYPE_5_1_CHANNELS
    };
    dsf_t *dsf = NULL;
    size_t written = 0;

    assert_int_equal(dsf_alloc(&dsf), DSF_SUCCESS);
    assert_int_equal(dsf_create(dsf, path, sample_rate, channel_types[channels], channels, 1),
                     DSF_SUCCESS);
    assert_int_equal(dsf_write_audio_data(dsf, dsd, size, &written), DSF_SUCCESS);
    if (id3) {
        assert_int_equal(dsf_write_metadata(dsf, id3, id3_size), DSF_SUCCESS);
    }
    assert_int_equal(dsf_finalize(dsf), DSF_SUCCESS);
    assert_int_equal(dsf_close(dsf), DSF_SUCCESS);
    dsf_free(dsf);
}

uint8_t *read_dsf(const char *path, size_t *size)
{
    dsf_t *dsf = NULL;
    dsf_file_info_t info;
    size_t bytes_read = 0;

    assert_int_equal(dsf_alloc(&dsf), DSF_SUCCESS);
    assert_int_equal(dsf_open(dsf, path), DSF_SUCCESS);
    assert_int_equal(dsf_get_file_info(dsf, &info), DSF_SUCCESS);

    *size = (size_t)(info.sample_count / 8 * info.channel_count);
    uint8_t *data = malloc(*size + 1);
    assert_non_null(data);
    if (*size > 0) {
        assert_int_equal(dsf_read_audio_data(dsf, data, *size, &bytes_read), DSF_SUCCESS);
    }
    assert_int_equal(bytes_read, *size);
    dsf_close(dsf);
    dsf_free(dsf);
    return data;
}

/* =============================================================================
 * DSDIFF
 * ===========================================================================*/

static uint8_t *put_id(uint8_t *p, const char *id)
{
    memcpy(p, id, 4);
    return p + 4;
}

static uint8_t *put_be(uint8_t *p, uint64_t value, int bytes)
{
    for (int i = bytes - 1; i >= 0; i--) {
        *p++ = (uint8_t)(value >> (8 * i));
    }
    return p;
}

static uint64_t get_be(const uint8_t *p, int bytes)
{
    uint64_t value = 0;
    for (int i = 0; i < bytes; i++) {
        value = value << 8 | p[i];
    }
    return value;
}

static uint8_t *put_chunk(uint8_t *p, const char *id, uint64_t size)
{
    return put_be(put_id(p, id), size, 8);
}

void write_dff(const char *path, const dff_spec_t *spec)
{
    static const char *const stereo[] = {"SLFT", "SRGT"};
    static const char *const surround[] = {"MLFT", "MRGT", "C   ", "LFE ", "LS  ", "RS  "};
    const uint64_t header = 12;
    const uint64_t mark = 22;

    uint64_t audio = 0;
    for (uint32_t i = 0; i < spec->frame_count; i++) {
        audio += spec->dst ? header + spec->frame_sizes[i] + spec->frame_sizes[i] % 2
                           : spec->frame_sizes[i];
    }
    if (spec->dst) {
        audio += header + 6;
    }

    uint64_t prop = 4 + (header + 4) + (header + 2 + 4 * (uint64_t)spec->channels) + (header + 6);
    uint64_t diin = spec->marker_count * (header + mark);
    uint64_t form = 4 + (header + 4) + (header + prop) + (header + audio + audio % 2) +
                    (diin ? header + diin : 0);

    uint8_t *file = calloc(1, (size_t)(header + form));
    assert_non_null(file);
    uint8_t *p = put_id(put_chunk(file, "FRM8", form), "DSD ");
    p = put_be(put_chunk(p, "FVER", 4), 0x01050000, 4);

    p = put_id(put_chunk(p, "PROP", prop), "SND ");
    p = put_be(put_chunk(p, "FS  ", 4), spec->sample_rate, 4);
    p = put_be(put_chunk(p, "CHNL", 2 + 4 * (uint64_t)spec->channels), spec->channels, 2);
    for (int i = 0; i < spec->channels; i++) {
        p = put_id(p, spec->channels == 2 ? stereo[i] : surround[i]);
    }
    p = put_be(put_id(put_chunk(p, "CMPR", 6), spec->dst ? "DST " : "DSD "), 0, 2);

    p = put_chunk(p, spec->dst ? "DST " : "DSD ", audio);
    if (spec->dst) {
        p = put_be(put_be(put_chunk(p, "FRTE", 6), spec->frame_count, 4), FRAME_RATE, 2);
    }
    for (uint32_t i = 0; i < spec->frame_count; i++) {
        uint32_t size = spec->frame_sizes[i];
        if (spec->dst) {
            p = put_chunk(p, "DSTF", size);
        }
        if (size > 0) {
            memcpy(p, spec->frames[i], size);
        }
        p += size + (spec->dst ? size % 2 : 0);
    }
    p += audio % 2;

    if (diin) {
        p = put_chunk(p, "DIIN", diin);
        for (size_t i = 0; i < spec->marker_count; i++) {
            uint32_t seconds = spec->markers[i].sample / spec->sample_rate;
            p = put_chunk(p, "MARK", mark);
            p = put_be(p, seconds / 3600, 2);
            p = put_be(p, seconds / 60 % 60, 1);
            p = put_be(p, seconds % 60, 1);
            p = put_be(p, spec->markers[i].sample % spec->sample_rate, 4);
            p = put_be(p, 0, 4);                        /* offset */
            p = put_be(p, spec->markers[i].type, 2);
            p = put_be(p, 0, 2);                        /* all channels */
            p = put_be(p, 0, 2);                        /* track flags */
            p = put_be(p, 0, 4);                        /* text length */
        }
    }

    assert_int_equal(p - file, header + form);
    write_file(path, file, (size_t)(header + form));
    free(file);
}

void write_dff_audio(const char *path, uint32_t sample_rate, uint16_t channels, bool dst,
                     const uint8_t *dsd, uint32_t frame_count,
                     const marker_t *markers, size_t marker_count)
{
    size_t frame_bytes = dsd_frame_bytes(sample_rate, channels);
    size_t stride = frame_bytes + 1;
    uint8_t *stored = calloc(frame_count, stride);
    const uint8_t **frames = calloc(frame_count, sizeof(*frames));
    uint32_t *sizes = calloc(frame_count, sizeof(*sizes));
    assert_non_null(stored);
    assert_non_null(frames);
    assert_non_null(sizes);

    for (uint32_t i = 0; i < frame_count; i++) {
        /* A DST frame that starts with a zero byte holds plain DSD */
        memcpy(stored + i * stride + 1, dsd + i * frame_bytes, frame_bytes);
        frames[i] = stored + i * stride + (dst ? 0 : 1);
        sizes[i] = (uint32_t)(frame_bytes + (dst ? 1 : 0));
    }

    dff_spec_t spec = {
        .sample_rate = sample_rate, .channels = channels, .dst = dst,
        .frames = frames, .frame_sizes = sizes, .frame_count = frame_count,
        .markers = markers, .marker_count = marker_count
    };
    write_dff(path, &spec);

    free(sizes);
    free(frames);
    free(stored);
}

uint8_t *read_dff(const char *path, bool dst, size_t *size, uint32_t *frame_count)
{
    size_t file_size;
    uint8_t *file = read_file(path, &file_size);
    uint8_t *out = malloc(file_size + 1);
    assert_non_null(out);
    bool found = false;

    *size = 0;
    if (frame_count) {
        *frame_count = 0;
    }

    /* FRM8 header and form type first, then the chunks */
    for (size_t pos = 16; pos + 12 <= file_size; ) {
        uint64_t chunk = get_be(file + pos + 4, 8);
        const uint8_t *body = file + pos + 12;
        assert_true(chunk <= file_size - pos - 12);

        if (!dst && memcmp(file + pos, "DSD ", 4) == 0) {
            memcpy(out, body, (size_t)chunk);
            *size = (size_t)chunk;
            found = true;
        } else if (dst && memcmp(file + pos, "DST ", 4) == 0) {
            for (uint64_t at = 0; at + 12 <= chunk; ) {
                uint64_t frame = get_be(body + at + 4, 8);
                assert_true(frame <= chunk - at - 12);
                if (memcmp(body + at, "DSTF", 4) == 0) {
                    memcpy(out + *size, body + at + 12, (size_t)frame);
                    *size += (size_t)frame;
                    if (frame_count) {
                        (*frame_count)++;
                    }
                }
                at += 12 + frame + frame % 2;
            }
            found = true;
        }
        pos += (size_t)(12 + chunk + chunk % 2);
    }

    free(file);
    if (!found) {
        fail_msg("No audio chunk in %s", path);
    }
    return out;
}

/* =============================================================================
 * WAV
 * ===========================================================================*/

static uint32_t get_le(const uint8_t *p, int bytes)
{
    uint32_t value = 0;
    for (int i = bytes - 1; i >= 0; i--) {
        value = value << 8 | p[i];
    }
    return value;
}

wav_file_t read_wav(const char *path)
{
    wav_file_t wav = {0};
    size_t size;

    wav.file = read_file(path, &size);
    assert_true(size >= 12);
    assert_memory_equal(wav.file, "RIFF", 4);
    assert_int_equal(get_le(wav.file + 4, 4) + 8, size);

    for (size_t pos = 12; pos + 8 <= size; ) {
        uint32_t chunk = get_le(wav.file + pos + 4, 4);
        const uint8_t *body = wav.file + pos + 8;
        assert_true(chunk <= size - pos - 8);

        if (memcmp(wav.file + pos, "fmt ", 4) == 0) {
            wav.channels = (uint16_t)get_le(body + 2, 2);
            wav.sample_rate = get_le(body + 4, 4);
            wav.bits = (uint16_t)get_le(body + 14, 2);
        } else if (memcmp(wav.file + pos, "data", 4) == 0) {
            wav.data = body;
            wav.size = chunk;
        }
        pos += 8 + (size_t)chunk + chunk % 2;
    }

    assert_non_null(wav.data);
    assert_int_not_equal(wav.channels, 0);
    return wav;
}

void free_wav(wav_file_t *wav)
{
    free(wav->file);
    wav->file = NULL;
}
