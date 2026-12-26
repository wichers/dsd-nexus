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

/* Builds DSDIFF files byte by byte, so tests can write what the library never would */

#ifndef TESTS_DFF_BUILDER_H
#define TESTS_DFF_BUILDER_H

#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    uint8_t data[16384];
    size_t size;
} dff_blob_t;

static inline void dff_bytes(dff_blob_t *b, const void *bytes, size_t size)
{
    assert_true(size <= sizeof(b->data) - b->size);
    memcpy(b->data + b->size, bytes, size);
    b->size += size;
}

static inline void dff_fill(dff_blob_t *b, uint8_t value, size_t size)
{
    assert_true(size <= sizeof(b->data) - b->size);
    memset(b->data + b->size, value, size);
    b->size += size;
}

/* Big-endian integer of 1 to 8 bytes */
static inline void dff_be(dff_blob_t *b, uint64_t value, int width)
{
    for (int i = width - 1; i >= 0; i--) {
        uint8_t byte = (uint8_t)(value >> (8 * i));
        dff_bytes(b, &byte, 1);
    }
}

static inline void dff_patch_size(dff_blob_t *b, size_t chunk, uint64_t size)
{
    size_t end = b->size;
    b->size = chunk + 4;
    dff_be(b, size, 8);
    b->size = end;
}

/* Returns the chunk position, to pass to dff_end() */
static inline size_t dff_begin(dff_blob_t *b, const char *id)
{
    size_t chunk = b->size;
    dff_bytes(b, id, 4);
    dff_be(b, 0, 8);
    return chunk;
}

static inline void dff_end(dff_blob_t *b, size_t chunk)
{
    size_t size = b->size - chunk - 12;
    dff_patch_size(b, chunk, size);
    if (size % 2 != 0) {
        dff_be(b, 0, 1);
    }
}

static inline void dff_chunk(dff_blob_t *b, const char *id, const void *data, size_t size)
{
    size_t chunk = dff_begin(b, id);
    dff_bytes(b, data, size);
    dff_end(b, chunk);
}

static inline size_t dff_begin_form(dff_blob_t *b)
{
    b->size = 0;
    size_t form = dff_begin(b, "FRM8");
    dff_bytes(b, "DSD ", 4);
    return form;
}

static inline void dff_fver(dff_blob_t *b)
{
    dff_chunk(b, "FVER", "\x01\x05\x00\x00", 4);
}

static inline void dff_fs(dff_blob_t *b, uint32_t sample_rate)
{
    size_t chunk = dff_begin(b, "FS  ");
    dff_be(b, sample_rate, 4);
    dff_end(b, chunk);
}

static inline void dff_chnl(dff_blob_t *b, const char *id1, const char *id2)
{
    size_t chunk = dff_begin(b, "CHNL");
    dff_be(b, 2, 2);
    dff_bytes(b, id1, 4);
    dff_bytes(b, id2, 4);
    dff_end(b, chunk);
}

/* compression is "DSD " or "DST " */
static inline void dff_cmpr(dff_blob_t *b, const char *compression)
{
    size_t chunk = dff_begin(b, "CMPR");
    dff_bytes(b, compression, 4);
    dff_bytes(b, "\x03" "abc", 4);
    dff_end(b, chunk);
}

static inline size_t dff_begin_prop(dff_blob_t *b)
{
    size_t prop = dff_begin(b, "PROP");
    dff_bytes(b, "SND ", 4);
    return prop;
}

/* FVER and a complete stereo DSD64 PROP */
static inline void dff_head(dff_blob_t *b, const char *compression)
{
    dff_fver(b);
    size_t prop = dff_begin_prop(b);
    dff_fs(b, 2822400);
    dff_chnl(b, "SLFT", "SRGT");
    dff_cmpr(b, compression);
    dff_end(b, prop);
}

static inline void dff_audio(dff_blob_t *b)
{
    size_t chunk = dff_begin(b, "DSD ");
    dff_fill(b, 0x69, 64);
    dff_end(b, chunk);
}

static inline void dff_frte(dff_blob_t *b, uint32_t frame_count, uint16_t frame_rate)
{
    size_t chunk = dff_begin(b, "FRTE");
    dff_be(b, frame_count, 4);
    dff_be(b, frame_rate, 2);
    dff_end(b, chunk);
}

/* Returns the file position of the frame data, as stored in a DSTI chunk */
static inline size_t dff_dstf(dff_blob_t *b, uint8_t value, size_t size)
{
    size_t chunk = dff_begin(b, "DSTF");
    dff_fill(b, value, size);
    dff_end(b, chunk);
    return chunk + 12;
}

static inline void dff_save(const dff_blob_t *b, const char *filename)
{
    FILE *f = fopen(filename, "wb");
    assert_non_null(f);
    assert_int_equal(fwrite(b->data, 1, b->size, f), b->size);
    assert_int_equal(fclose(f), 0);
}

#endif /* TESTS_DFF_BUILDER_H */
