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

#include <libdsdiff/dsdiff.h>

#include "dsdiff_chunks.h"
#include "dsdiff_io.h"
#include "dsdiff_types.h"

#include <libsautil/mem.h>

#include <stdlib.h>
#include <string.h>

/* =============================================================================
 * File Open Operations
 * ===========================================================================*/

int dsdiff_chunk_file_open(dsdiff_chunk_t **chunk, const char *filename, dsdiff_file_mode_t mode) {
    dsdiff_chunk_t *cf;
    int ret;

    if (!chunk) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    cf = (dsdiff_chunk_t *)sa_mallocz(sizeof(dsdiff_chunk_t));
    if (!cf) {
        return DSDIFF_ERROR_OUT_OF_MEMORY;
    }

    switch (mode) {
        case DSDIFF_FILE_MODE_READ:   ret = dsdiff_io_open_read(cf, filename); break;
        case DSDIFF_FILE_MODE_WRITE:  ret = dsdiff_io_open_write(cf, filename); break;
        case DSDIFF_FILE_MODE_MODIFY: ret = dsdiff_io_open_modify(cf, filename); break;
        default:                      ret = DSDIFF_ERROR_INVALID_MODE; break;
    }
    if (ret != DSDIFF_SUCCESS) {
        sa_free(cf);
        return ret;
    }

    *chunk = cf;
    return DSDIFF_SUCCESS;
}

int dsdiff_chunk_file_close(dsdiff_chunk_t *chunk) {
    int ret = dsdiff_io_close(chunk);

    sa_free(chunk);
    return ret;
}

/* =============================================================================
 * Generic Chunk Operations
 * ===========================================================================*/

int dsdiff_chunk_read_header(dsdiff_chunk_t *chunk, dsdiff_chunk_info_t *info) {
    uint32_t fourcc;
    int ret;

    if (!chunk || !info) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    ret = dsdiff_io_get_position(chunk, &info->header_pos);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    ret = dsdiff_io_read_chunk_id(chunk, &fourcc);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    ret = dsdiff_io_read_uint64_be(chunk, &info->size);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    info->data_start = info->header_pos + DSDIFF_CHUNK_HEADER_SIZE;

    switch (fourcc) {
#define AS_CASE(name, a, b, c, d, desc) \
        case name##_FOURCC: \
            info->type = DSDIFF_CHUNK_##name; \
            break;
        DSDIFF_CHUNK_LIST(AS_CASE)
#undef AS_CASE
        default:
            info->type = DSDIFF_CHUNK_UNKNOWN;
            break;
    }

    return DSDIFF_SUCCESS;
}

int dsdiff_chunk_next(dsdiff_chunk_t *chunk, uint64_t parent_end, dsdiff_chunk_info_t *info) {
    uint64_t position;
    int ret;

    if (!info) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    ret = dsdiff_io_get_position(chunk, &position);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    if (position > parent_end || parent_end - position < DSDIFF_CHUNK_HEADER_SIZE) {
        return DSDIFF_ERROR_END_OF_DATA;
    }

    ret = dsdiff_chunk_read_header(chunk, info);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    if (info->size > parent_end - info->data_start) {
        return DSDIFF_ERROR_INVALID_CHUNK;
    }

    /* Some writers leave out the pad byte after the last chunk */
    info->data_end = info->data_start + info->size;
    info->next = info->data_end;
    if (info->size % 2 != 0 && info->next < parent_end) {
        info->next++;
    }

    return DSDIFF_SUCCESS;
}

/**
 * @brief Read text that the caller has checked to lie inside the chunk
 */
static int dsdiff_chunk_read_text(dsdiff_chunk_t *chunk, uint64_t length, char **text) {
    char *buffer;
    int ret;

    if (length >= INT32_MAX) {
        return DSDIFF_ERROR_INVALID_CHUNK;
    }

    buffer = (char *)sa_malloc((size_t)length + 1);
    if (!buffer) {
        return DSDIFF_ERROR_OUT_OF_MEMORY;
    }

    ret = dsdiff_io_read_string(chunk, (size_t)length, buffer);
    if (ret != DSDIFF_SUCCESS) {
        sa_free(buffer);
        return ret;
    }

    *text = buffer;
    return DSDIFF_SUCCESS;
}

/**
 * @brief Read a chunk body that is a 32-bit length followed by text
 */
static int dsdiff_chunk_read_counted_text(dsdiff_chunk_t *chunk, uint64_t size, char **text) {
    uint32_t length;
    int ret;

    if (!chunk || !text) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    *text = NULL;

    if (size < sizeof(length)) {
        return DSDIFF_ERROR_INVALID_CHUNK;
    }

    ret = dsdiff_io_read_uint32_be(chunk, &length);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    if (length > size - sizeof(length)) {
        return DSDIFF_ERROR_INVALID_CHUNK;
    }

    return dsdiff_chunk_read_text(chunk, length, text);
}

int dsdiff_chunk_write_header(dsdiff_chunk_t *chunk, uint32_t fourcc, uint64_t size,
                              uint64_t *header_pos) {
    int ret;

    ret = dsdiff_io_get_position(chunk, header_pos);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    ret = dsdiff_io_write_chunk_id(chunk, fourcc);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    return dsdiff_io_write_uint64_be(chunk, size);
}

int dsdiff_chunk_patch_size(dsdiff_chunk_t *chunk, uint64_t header_pos, uint64_t size) {
    int ret;

    ret = dsdiff_io_set_position(chunk, header_pos + sizeof(uint32_t));
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    return dsdiff_io_write_uint64_be(chunk, size);
}

/* =============================================================================
 * FRM8 Container Chunk (Form Container)
 * ===========================================================================*/

int dsdiff_chunk_write_frm8_header(dsdiff_chunk_t *chunk, uint64_t chunk_size) {
    int ret;

    if (!chunk) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    ret = dsdiff_io_write_chunk_id(chunk, FRM8_FOURCC);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    ret = dsdiff_io_write_uint64_be(chunk, chunk_size);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    /* The form type is "DSD " for DST audio too; the CMPR chunk tells them apart */
    return dsdiff_io_write_chunk_id(chunk, DSD_FOURCC);
}

/* =============================================================================
 * FVER Chunk (Format Version)
 * ===========================================================================*/

int dsdiff_chunk_write_fver(dsdiff_chunk_t *chunk, uint32_t version) {
    int ret;

    if (!chunk) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    ret = dsdiff_io_write_chunk_id(chunk, FVER_FOURCC);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    ret = dsdiff_io_write_uint64_be(chunk, sizeof(version));
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    return dsdiff_io_write_uint32_be(chunk, version);
}

int dsdiff_chunk_read_fver(dsdiff_chunk_t *chunk, uint64_t size, uint32_t *version) {
    if (!chunk || !version) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    if (size != sizeof(*version)) {
        return DSDIFF_ERROR_INVALID_CHUNK;
    }

    return dsdiff_io_read_uint32_be(chunk, version);
}

/* =============================================================================
 * PROP Chunk (Property Container)
 * ===========================================================================*/

int dsdiff_chunk_write_prop_header(dsdiff_chunk_t *chunk, uint64_t chunk_size) {
    int ret;

    if (!chunk) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    ret = dsdiff_io_write_chunk_id(chunk, PROP_FOURCC);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    ret = dsdiff_io_write_uint64_be(chunk, chunk_size);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    return dsdiff_io_write_chunk_id(chunk, SND_FOURCC);
}

int dsdiff_chunk_read_prop_type(dsdiff_chunk_t *chunk, uint64_t size) {
    uint32_t prop_type;
    int ret;

    if (!chunk) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    if (size < sizeof(prop_type)) {
        return DSDIFF_ERROR_INVALID_CHUNK;
    }

    ret = dsdiff_io_read_chunk_id(chunk, &prop_type);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    return prop_type == SND_FOURCC ? DSDIFF_SUCCESS : DSDIFF_ERROR_INVALID_FILE;
}

/* =============================================================================
 * FS Chunk (Sample Rate)
 * ===========================================================================*/

int dsdiff_chunk_write_fs(dsdiff_chunk_t *chunk, uint32_t sample_rate) {
    int ret;

    if (!chunk) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    ret = dsdiff_io_write_chunk_id(chunk, FS_FOURCC);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    ret = dsdiff_io_write_uint64_be(chunk, sizeof(sample_rate));
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    return dsdiff_io_write_uint32_be(chunk, sample_rate);
}

int dsdiff_chunk_read_fs(dsdiff_chunk_t *chunk, uint64_t size, uint32_t *sample_rate) {
    if (!chunk || !sample_rate) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    if (size != sizeof(*sample_rate)) {
        return DSDIFF_ERROR_INVALID_CHUNK;
    }

    return dsdiff_io_read_uint32_be(chunk, sample_rate);
}

/* =============================================================================
 * CHNL Chunk (Channel Configuration)
 * ===========================================================================*/

int dsdiff_channel_id_to_fourcc(dsdiff_channel_id_t channel_id, uint32_t *fourcc) {
    switch ((int)channel_id) {
#define AS_CASE(name, a, b, c, d, id, desc) \
        case id: \
            *fourcc = name##_FOURCC; \
            return DSDIFF_SUCCESS;
        DSDIFF_CHANNEL_LIST(AS_CASE)
#undef AS_CASE
        default:
            break;
    }

    if ((int)channel_id < DSDIFF_CHAN_C000 || (int)channel_id > DSDIFF_CHAN_C999) {
        return DSDIFF_ERROR_INVALID_CHANNELS;
    }

    *fourcc = MAKE_MARKER('C', '0' + (uint32_t)channel_id / 100,
                          '0' + (uint32_t)channel_id / 10 % 10,
                          '0' + (uint32_t)channel_id % 10);
    return DSDIFF_SUCCESS;
}

static dsdiff_channel_id_t dsdiff_channel_id_from_fourcc(uint32_t fourcc) {
    uint8_t c[4];

    switch (fourcc) {
#define AS_CASE(name, a, b, c, d, id, desc) \
        case name##_FOURCC: \
            return DSDIFF_CHAN_##name;
        DSDIFF_CHANNEL_LIST(AS_CASE)
#undef AS_CASE
        default:
            break;
    }

    /* A fourcc holds its characters in file order */
    memcpy(c, &fourcc, sizeof(c));
    if (c[0] != 'C' || c[1] < '0' || c[1] > '9' || c[2] < '0' || c[2] > '9' ||
        c[3] < '0' || c[3] > '9') {
        return DSDIFF_CHAN_INVALID;
    }

    return (dsdiff_channel_id_t)((c[1] - '0') * 100 + (c[2] - '0') * 10 + (c[3] - '0'));
}

int dsdiff_chunk_write_chnl(dsdiff_chunk_t *chunk,
                             uint16_t channel_count,
                             const dsdiff_channel_id_t *channel_ids) {
    int ret;

    if (!chunk || !channel_ids) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    ret = dsdiff_io_write_chunk_id(chunk, CHNL_FOURCC);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    ret = dsdiff_io_write_uint64_be(chunk, 2 + (uint64_t)channel_count * 4);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    ret = dsdiff_io_write_uint16_be(chunk, channel_count);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    for (uint16_t i = 0; i < channel_count; i++) {
        uint32_t code;

        ret = dsdiff_channel_id_to_fourcc(channel_ids[i], &code);
        if (ret != DSDIFF_SUCCESS) {
            return ret;
        }

        ret = dsdiff_io_write_chunk_id(chunk, code);
        if (ret != DSDIFF_SUCCESS) {
            return ret;
        }
    }

    return DSDIFF_SUCCESS;
}

int dsdiff_chunk_read_chnl(dsdiff_chunk_t *chunk, uint64_t size,
                            uint16_t *channel_count,
                            dsdiff_channel_id_t **channel_ids) {
    uint16_t num_ch;
    dsdiff_channel_id_t *ch_ids;
    int ret;

    if (!chunk || !channel_count || !channel_ids) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    if (size < sizeof(num_ch)) {
        return DSDIFF_ERROR_INVALID_CHUNK;
    }

    ret = dsdiff_io_read_uint16_be(chunk, &num_ch);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    if (num_ch == 0 || num_ch > DSDIFF_MAX_CHANNELS ||
        size != sizeof(uint16_t) + sizeof(uint32_t) * num_ch) {
        return DSDIFF_ERROR_INVALID_CHUNK;
    }

    ch_ids = (dsdiff_channel_id_t *)sa_malloc(num_ch * sizeof(dsdiff_channel_id_t));
    if (!ch_ids) {
        return DSDIFF_ERROR_OUT_OF_MEMORY;
    }

    for (uint16_t i = 0; i < num_ch; i++) {
        uint32_t code;

        ret = dsdiff_io_read_chunk_id(chunk, &code);
        if (ret != DSDIFF_SUCCESS) {
            sa_free(ch_ids);
            return ret;
        }

        ch_ids[i] = dsdiff_channel_id_from_fourcc(code);
    }

    *channel_count = num_ch;
    *channel_ids = ch_ids;

    return DSDIFF_SUCCESS;
}

/* =============================================================================
 * CMPR Chunk (Compression Type)
 * ===========================================================================*/

int dsdiff_chunk_write_cmpr(dsdiff_chunk_t *chunk,
                             dsdiff_audio_type_t compression_type,
                             const char *compression_name) {
    uint32_t fourcc;
    size_t str_len;
    uint64_t chunk_size;
    int ret;

    if (!chunk || !compression_name) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    fourcc = (compression_type == DSDIFF_AUDIO_DST) ? DST_FOURCC : DSD_FOURCC;
    str_len = strlen(compression_name);

    chunk_size = 4;
    chunk_size += 1;
    chunk_size += str_len;
    if ((str_len % 2) == 0) {
        chunk_size += 1;
    }

    ret = dsdiff_io_write_chunk_id(chunk, CMPR_FOURCC);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    ret = dsdiff_io_write_uint64_be(chunk, chunk_size);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    ret = dsdiff_io_write_chunk_id(chunk, fourcc);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    ret = dsdiff_io_write_pstring(chunk, (uint16_t)str_len, compression_name);

    return ret;
}

int dsdiff_chunk_read_cmpr(dsdiff_chunk_t *chunk, uint64_t size,
                            dsdiff_audio_type_t *compression_type) {
    uint32_t fourcc;
    int ret;

    if (!chunk || !compression_type) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    if (size < sizeof(fourcc)) {
        return DSDIFF_ERROR_INVALID_CHUNK;
    }

    ret = dsdiff_io_read_chunk_id(chunk, &fourcc);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    switch (fourcc) {
        case DSD_FOURCC:
            *compression_type = DSDIFF_AUDIO_DSD;
            return DSDIFF_SUCCESS;
        case DST_FOURCC:
            *compression_type = DSDIFF_AUDIO_DST;
            return DSDIFF_SUCCESS;
        default:
            return DSDIFF_ERROR_UNSUPPORTED_COMPRESSION;
    }
}

/* =============================================================================
 * ABSS Chunk (Absolute Start Time)
 * ===========================================================================*/

int dsdiff_chunk_write_abss(dsdiff_chunk_t *chunk,
                             const dsdiff_timecode_t *timecode) {
    int ret;

    if (!chunk || !timecode) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    ret = dsdiff_io_write_chunk_id(chunk, ABSS_FOURCC);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    ret = dsdiff_io_write_uint64_be(chunk, 8);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    ret = dsdiff_io_write_uint16_be(chunk, timecode->hours);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    ret = dsdiff_io_write_uint8(chunk, timecode->minutes);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    ret = dsdiff_io_write_uint8(chunk, timecode->seconds);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    return dsdiff_io_write_uint32_be(chunk, timecode->samples);
}

int dsdiff_chunk_read_abss(dsdiff_chunk_t *chunk, uint64_t size,
                            dsdiff_timecode_t *timecode) {
    int ret;

    if (!chunk || !timecode) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    if (size != 8) {
        return DSDIFF_ERROR_INVALID_CHUNK;
    }

    ret = dsdiff_io_read_uint16_be(chunk, &timecode->hours);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    ret = dsdiff_io_read_uint8(chunk, &timecode->minutes);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    ret = dsdiff_io_read_uint8(chunk, &timecode->seconds);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    return dsdiff_io_read_uint32_be(chunk, &timecode->samples);
}

/* =============================================================================
 * LSCO Chunk (Loudspeaker Configuration)
 * ===========================================================================*/

int dsdiff_chunk_write_lsco(dsdiff_chunk_t *chunk,
                             dsdiff_loudspeaker_config_t config) {
    int ret;

    if (!chunk) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    ret = dsdiff_io_write_chunk_id(chunk, LSCO_FOURCC);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    ret = dsdiff_io_write_uint64_be(chunk, 2);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    return dsdiff_io_write_uint16_be(chunk, config);
}

int dsdiff_chunk_read_lsco(dsdiff_chunk_t *chunk, uint64_t size,
                            dsdiff_loudspeaker_config_t *config) {
    uint16_t cfg;
    int ret;

    if (!chunk || !config) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    if (size != 2) {
        return DSDIFF_ERROR_INVALID_CHUNK;
    }

    ret = dsdiff_io_read_uint16_be(chunk, &cfg);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    *config = (dsdiff_loudspeaker_config_t)cfg;
    return DSDIFF_SUCCESS;
}

/* =============================================================================
 * DSD Sound Data Chunk
 * ===========================================================================*/

/* =============================================================================
 * DST Sound Data Chunk (Compressed Audio)
 * ===========================================================================*/

/* =============================================================================
 * FRTE Chunk (DST Frame Information)
 * ===========================================================================*/

int dsdiff_chunk_write_frte(dsdiff_chunk_t *chunk,
                             uint32_t frame_count,
                             uint16_t frame_rate) {
    int ret;

    if (!chunk) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    ret = dsdiff_io_write_chunk_id(chunk, FRTE_FOURCC);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    ret = dsdiff_io_write_uint64_be(chunk, 6);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    ret = dsdiff_io_write_uint32_be(chunk, frame_count);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    return dsdiff_io_write_uint16_be(chunk, frame_rate);
}

int dsdiff_chunk_read_frte(dsdiff_chunk_t *chunk, uint64_t size,
                            uint32_t *frame_count,
                            uint16_t *frame_rate) {
    int ret;

    if (!chunk || !frame_rate || !frame_count) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    if (size != 6) {
        return DSDIFF_ERROR_INVALID_CHUNK;
    }

    ret = dsdiff_io_read_uint32_be(chunk, frame_count);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    return dsdiff_io_read_uint16_be(chunk, frame_rate);
}

/* =============================================================================
 * DSTF Chunk (DST Frame Data)
 * ===========================================================================*/

int dsdiff_chunk_write_dstf(dsdiff_chunk_t *chunk, size_t frame_size,
                            const uint8_t *frame_data, uint64_t *position) {
    int ret;
    size_t bytes_written;

    if (!chunk || !frame_data) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    ret = dsdiff_io_write_chunk_id(chunk, DSTF_FOURCC);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    ret = dsdiff_io_write_uint64_be(chunk, frame_size);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    if (position) {
        ret = dsdiff_io_get_position(chunk, position);
        if (ret != DSDIFF_SUCCESS) {
            return ret;
        }
    }

    ret = dsdiff_io_write_bytes(chunk, frame_data, (uint32_t) frame_size, &bytes_written);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }
    if (bytes_written != frame_size) {
        return DSDIFF_ERROR_WRITE_FAILED;
    }

    if ((frame_size % 2) != 0) {
        ret = dsdiff_io_write_pad_byte(chunk);
        if (ret != DSDIFF_SUCCESS) {
            return ret;
        }
    }

    return DSDIFF_SUCCESS;
}

/* =============================================================================
 * DSTC Chunk (DST CRC Data)
 * ===========================================================================*/

int dsdiff_chunk_write_dstc(dsdiff_chunk_t *chunk, size_t crc_size,
                            const uint8_t *crc_data) {
    int ret;
    size_t bytes_written;

    if (!chunk || !crc_data) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    ret = dsdiff_io_write_chunk_id(chunk, DSTC_FOURCC);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    ret = dsdiff_io_write_uint64_be(chunk, crc_size);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    ret = dsdiff_io_write_bytes(chunk, crc_data, (size_t)crc_size, &bytes_written);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }
    if (bytes_written != (size_t)crc_size) {
        return DSDIFF_ERROR_WRITE_FAILED;
    }

    if ((crc_size % 2) != 0) {
        ret = dsdiff_io_write_pad_byte(chunk);
        if (ret != DSDIFF_SUCCESS) {
            return ret;
        }
    }

    return DSDIFF_SUCCESS;
}

/* =============================================================================
 * DSTI Chunk (DST Sound Index)
 * ===========================================================================*/

int dsdiff_chunk_write_dsti_contents(dsdiff_chunk_t *chunk,
                                      uint64_t frame_count,
                                      const dsdiff_index_t *indexes) {
    uint64_t chunk_size;
    uint64_t i;
    int ret;

    if (!chunk || !indexes) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    chunk_size = frame_count * DSDIFF_INDEX_ENTRY_SIZE;

    ret = dsdiff_io_write_chunk_id(chunk, DSTI_FOURCC);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    ret = dsdiff_io_write_uint64_be(chunk, chunk_size);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    for (i = 0; i < frame_count; i++) {
        ret = dsdiff_io_write_uint64_be(chunk, indexes[i].offset);
        if (ret != DSDIFF_SUCCESS) {
            return ret;
        }

        ret = dsdiff_io_write_uint32_be(chunk, indexes[i].length);
        if (ret != DSDIFF_SUCCESS) {
            return ret;
        }
    }

    return DSDIFF_SUCCESS;
}

int dsdiff_chunk_read_dsti_contents(dsdiff_chunk_t *chunk,
                                     uint64_t frame_count,
                                     dsdiff_index_t *indexes) {
    int ret;

    if (!chunk || !indexes) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    for (uint64_t i = 0; i < frame_count; i++) {
        ret = dsdiff_io_read_uint64_be(chunk, &indexes[i].offset);
        if (ret != DSDIFF_SUCCESS) {
            return ret;
        }

        ret = dsdiff_io_read_uint32_be(chunk, &indexes[i].length);
        if (ret != DSDIFF_SUCCESS) {
            return ret;
        }
    }

    return DSDIFF_SUCCESS;
}

/* =============================================================================
 * COMT Chunk (Comments)
 * ===========================================================================*/

int dsdiff_chunk_write_comt(dsdiff_chunk_t *chunk,
                             uint16_t comment_count,
                             const dsdiff_comment_t *comments) {
    uint64_t chunk_size = 2;
    uint16_t i;
    int ret;

    if (!chunk || !comments) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    for (i = 0; i < comment_count; i++) {
        uint32_t text_len = comments[i].text ? (uint32_t)strlen(comments[i].text) : 0;
        chunk_size += DSDIFF_COMMENT_HEADER_SIZE;
        chunk_size += text_len;
        if ((text_len % 2) != 0) {
            chunk_size++;
        }
    }

    ret = dsdiff_io_write_chunk_id(chunk, COMT_FOURCC);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    ret = dsdiff_io_write_uint64_be(chunk, chunk_size);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    ret = dsdiff_io_write_uint16_be(chunk, comment_count);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    for (i = 0; i < comment_count; i++) {
        uint32_t text_len = comments[i].text ? (uint32_t)strlen(comments[i].text) : 0;

        ret = dsdiff_io_write_uint16_be(chunk, comments[i].year);
        if (ret != DSDIFF_SUCCESS) return ret;
        ret = dsdiff_io_write_uint8(chunk, comments[i].month);
        if (ret != DSDIFF_SUCCESS) return ret;
        ret = dsdiff_io_write_uint8(chunk, comments[i].day);
        if (ret != DSDIFF_SUCCESS) return ret;
        ret = dsdiff_io_write_uint8(chunk, comments[i].hour);
        if (ret != DSDIFF_SUCCESS) return ret;
        ret = dsdiff_io_write_uint8(chunk, comments[i].minute);
        if (ret != DSDIFF_SUCCESS) return ret;

        ret = dsdiff_io_write_uint16_be(chunk, comments[i].comment_type);
        if (ret != DSDIFF_SUCCESS) return ret;

        ret = dsdiff_io_write_uint16_be(chunk, comments[i].comment_ref);
        if (ret != DSDIFF_SUCCESS) return ret;

        ret = dsdiff_io_write_uint32_be(chunk, text_len);
        if (ret != DSDIFF_SUCCESS) return ret;

        if (text_len > 0 && comments[i].text) {
            ret = dsdiff_io_write_string(chunk, text_len, comments[i].text);
            if (ret != DSDIFF_SUCCESS) return ret;
        }

        if ((text_len % 2) != 0) {
            ret = dsdiff_io_write_pad_byte(chunk);
            if (ret != DSDIFF_SUCCESS) return ret;
        }
    }

    return DSDIFF_SUCCESS;
}

void dsdiff_comments_free(dsdiff_comment_t *comments, uint16_t comment_count) {
    if (!comments) {
        return;
    }

    for (uint16_t i = 0; i < comment_count; i++) {
        sa_free(comments[i].text);
    }
    sa_free(comments);
}

static int dsdiff_chunk_read_comment(dsdiff_chunk_t *chunk, uint64_t *remaining,
                                     dsdiff_comment_t *comment) {
    int ret;

    if (*remaining < DSDIFF_COMMENT_HEADER_SIZE) {
        return DSDIFF_ERROR_INVALID_CHUNK;
    }

    ret = dsdiff_io_read_uint16_be(chunk, &comment->year);
    if (ret != DSDIFF_SUCCESS) return ret;
    ret = dsdiff_io_read_uint8(chunk, &comment->month);
    if (ret != DSDIFF_SUCCESS) return ret;
    ret = dsdiff_io_read_uint8(chunk, &comment->day);
    if (ret != DSDIFF_SUCCESS) return ret;
    ret = dsdiff_io_read_uint8(chunk, &comment->hour);
    if (ret != DSDIFF_SUCCESS) return ret;
    ret = dsdiff_io_read_uint8(chunk, &comment->minute);
    if (ret != DSDIFF_SUCCESS) return ret;
    ret = dsdiff_io_read_uint16_be(chunk, &comment->comment_type);
    if (ret != DSDIFF_SUCCESS) return ret;
    ret = dsdiff_io_read_uint16_be(chunk, &comment->comment_ref);
    if (ret != DSDIFF_SUCCESS) return ret;
    ret = dsdiff_io_read_uint32_be(chunk, &comment->text_length);
    if (ret != DSDIFF_SUCCESS) return ret;

    *remaining -= DSDIFF_COMMENT_HEADER_SIZE;
    if (comment->text_length > *remaining) {
        return DSDIFF_ERROR_INVALID_CHUNK;
    }

    if (comment->text_length == 0) {
        return DSDIFF_SUCCESS;
    }

    ret = dsdiff_chunk_read_text(chunk, comment->text_length, &comment->text);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    *remaining -= comment->text_length;
    if (comment->text_length % 2 != 0 && *remaining > 0) {
        *remaining -= 1;
        ret = dsdiff_io_read_pad_byte(chunk);
    }

    return ret;
}

int dsdiff_chunk_read_comt(dsdiff_chunk_t *chunk, uint64_t size, uint16_t *comment_count,
                            dsdiff_comment_t **comments) {
    uint64_t remaining;
    uint16_t num;
    dsdiff_comment_t *comment_array;
    int ret;

    if (!chunk || !comment_count || !comments) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    if (size < sizeof(num)) {
        return DSDIFF_ERROR_INVALID_CHUNK;
    }

    ret = dsdiff_io_read_uint16_be(chunk, &num);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    remaining = size - sizeof(num);
    if (num > remaining / DSDIFF_COMMENT_HEADER_SIZE) {
        return DSDIFF_ERROR_INVALID_CHUNK;
    }

    if (num == 0) {
        return DSDIFF_SUCCESS;
    }

    comment_array = (dsdiff_comment_t *)sa_calloc(num, sizeof(dsdiff_comment_t));
    if (!comment_array) {
        return DSDIFF_ERROR_OUT_OF_MEMORY;
    }

    for (uint16_t i = 0; i < num; i++) {
        ret = dsdiff_chunk_read_comment(chunk, &remaining, &comment_array[i]);
        if (ret != DSDIFF_SUCCESS) {
            dsdiff_comments_free(comment_array, num);
            return ret;
        }
    }

    *comment_count = num;
    *comments = comment_array;
    return DSDIFF_SUCCESS;
}

/* =============================================================================
 * DIIN Chunk (Edited Master Information)
 * ===========================================================================*/

/* =============================================================================
 * EMID Chunk (Edited Master ID)
 * ===========================================================================*/

int dsdiff_chunk_write_emid(dsdiff_chunk_t *chunk, size_t text_length, const char *emid) {
    uint64_t chunk_size;
    int ret;

    if (!chunk || !emid) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    chunk_size = text_length;

    ret = dsdiff_io_write_chunk_id(chunk, EMID_FOURCC);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    ret = dsdiff_io_write_uint64_be(chunk, chunk_size);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    ret = dsdiff_io_write_string(chunk, text_length, emid);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    if ((text_length % 2) != 0) {
        ret = dsdiff_io_write_pad_byte(chunk);
    }

    return ret;
}

int dsdiff_chunk_read_emid(dsdiff_chunk_t *chunk, uint64_t size, char **emid) {
    if (!chunk || !emid) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    *emid = NULL;
    return dsdiff_chunk_read_text(chunk, size, emid);
}

/* =============================================================================
 * MARK Chunk (Markers)
 * ===========================================================================*/

int dsdiff_chunk_write_mark(dsdiff_chunk_t *chunk,
                                const dsdiff_marker_t *marker) {
    uint64_t chunk_size;
    uint32_t text_len;
    int ret;

    if (!chunk || !marker) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    text_len = marker->marker_text ? (uint32_t)strlen(marker->marker_text) : 0;
    chunk_size = (uint64_t)text_len + DSDIFF_MARKER_HEADER_SIZE;

    if (chunk_size % 2 != 0) {
        chunk_size++;
    }

    ret = dsdiff_io_write_chunk_id(chunk, MARK_FOURCC);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    ret = dsdiff_io_write_uint64_be(chunk, chunk_size);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    ret = dsdiff_io_write_uint16_be(chunk, (uint16_t)marker->time.hours);
    if (ret != DSDIFF_SUCCESS) return ret;
    ret = dsdiff_io_write_uint8(chunk, marker->time.minutes);
    if (ret != DSDIFF_SUCCESS) return ret;
    ret = dsdiff_io_write_uint8(chunk, marker->time.seconds);
    if (ret != DSDIFF_SUCCESS) return ret;
    ret = dsdiff_io_write_uint32_be(chunk, marker->time.samples);
    if (ret != DSDIFF_SUCCESS) return ret;

    ret = dsdiff_io_write_int32_be(chunk, marker->offset);
    if (ret != DSDIFF_SUCCESS) return ret;

    ret = dsdiff_io_write_uint16_be(chunk, marker->mark_type);
    if (ret != DSDIFF_SUCCESS) return ret;

    ret = dsdiff_io_write_uint16_be(chunk, marker->mark_channel);
    if (ret != DSDIFF_SUCCESS) return ret;

    ret = dsdiff_io_write_uint16_be(chunk, marker->track_flags);
    if (ret != DSDIFF_SUCCESS) return ret;

    ret = dsdiff_io_write_uint32_be(chunk, text_len);
    if (ret != DSDIFF_SUCCESS) return ret;

    ret = dsdiff_io_write_string(chunk, text_len,
                                  marker->marker_text ? marker->marker_text : "");
    if (ret != DSDIFF_SUCCESS) return ret;

    if (text_len % 2 != 0) {
        ret = dsdiff_io_write_pad_byte(chunk);
    }

    return ret;
}

int dsdiff_chunk_read_mark(dsdiff_chunk_t *chunk, uint64_t size,
                               dsdiff_marker_t *marker) {
    int ret;

    if (!chunk || !marker) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    marker->marker_text = NULL;

    if (size < DSDIFF_MARKER_HEADER_SIZE) {
        return DSDIFF_ERROR_INVALID_CHUNK;
    }

    ret = dsdiff_io_read_uint16_be(chunk, &marker->time.hours);
    if (ret != DSDIFF_SUCCESS) return ret;
    ret = dsdiff_io_read_uint8(chunk, &marker->time.minutes);
    if (ret != DSDIFF_SUCCESS) return ret;
    ret = dsdiff_io_read_uint8(chunk, &marker->time.seconds);
    if (ret != DSDIFF_SUCCESS) return ret;
    ret = dsdiff_io_read_uint32_be(chunk, &marker->time.samples);
    if (ret != DSDIFF_SUCCESS) return ret;

    ret = dsdiff_io_read_int32_be(chunk, &marker->offset);
    if (ret != DSDIFF_SUCCESS) return ret;

    {
        uint16_t mark_type_temp;
        ret = dsdiff_io_read_uint16_be(chunk, &mark_type_temp);
        if (ret != DSDIFF_SUCCESS) return ret;
        marker->mark_type = (dsdiff_mark_type_t)mark_type_temp;
        }

    {
        uint16_t mark_channel_temp;
        ret = dsdiff_io_read_uint16_be(chunk, &mark_channel_temp);
        if (ret != DSDIFF_SUCCESS) return ret;
        marker->mark_channel = (dsdiff_mark_channel_t)mark_channel_temp;
        }

    {
        uint16_t track_flags_temp;
        ret = dsdiff_io_read_uint16_be(chunk, &track_flags_temp);
        if (ret != DSDIFF_SUCCESS) return ret;
        marker->track_flags = (dsdiff_track_flags_t)track_flags_temp;
        }

    ret = dsdiff_io_read_uint32_be(chunk, &marker->text_length);
    if (ret != DSDIFF_SUCCESS) return ret;

    if (marker->text_length > size - DSDIFF_MARKER_HEADER_SIZE) {
        return DSDIFF_ERROR_INVALID_CHUNK;
    }

    if (marker->text_length == 0) {
        return DSDIFF_SUCCESS;
    }

    return dsdiff_chunk_read_text(chunk, marker->text_length, &marker->marker_text);
}

/* =============================================================================
 * DIAR Chunk (Artist)
 * ===========================================================================*/

int dsdiff_chunk_write_diar(dsdiff_chunk_t *chunk, size_t text_length, const char *artist) {
    uint64_t chunk_size;
    uint32_t len32;
    int ret;

    if (!chunk || !artist) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    if (text_length > UINT32_MAX) {
        return DSDIFF_ERROR_INVALID_ARG;
    }
    len32 = (uint32_t)text_length;

    chunk_size = (uint64_t)len32 + 4;
    chunk_size += len32 % 2;

    ret = dsdiff_io_write_chunk_id(chunk, DIAR_FOURCC);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    ret = dsdiff_io_write_uint64_be(chunk, chunk_size);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    ret = dsdiff_io_write_uint32_be(chunk, len32);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    ret = dsdiff_io_write_string(chunk, text_length, artist);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    if ((len32 % 2) != 0) {
        ret = dsdiff_io_write_pad_byte(chunk);
    }

    return ret;
}

int dsdiff_chunk_read_diar(dsdiff_chunk_t *chunk, uint64_t size, char **artist) {
    return dsdiff_chunk_read_counted_text(chunk, size, artist);
}

/* =============================================================================
 * DITI Chunk (Title)
 * ===========================================================================*/

int dsdiff_chunk_write_diti(dsdiff_chunk_t *chunk, size_t text_length, const char *title) {
    uint64_t chunk_size;
    uint32_t len32;
    int ret;

    if (!chunk || !title) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    if (text_length > UINT32_MAX) {
        return DSDIFF_ERROR_INVALID_ARG;
    }
    len32 = (uint32_t)text_length;

    chunk_size = (uint64_t)len32 + 4;
    chunk_size += len32 % 2;

    ret = dsdiff_io_write_chunk_id(chunk, DITI_FOURCC);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    ret = dsdiff_io_write_uint64_be(chunk, chunk_size);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    ret = dsdiff_io_write_uint32_be(chunk, len32);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    ret = dsdiff_io_write_string(chunk, text_length, title);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    if ((len32 % 2) != 0) {
        ret = dsdiff_io_write_pad_byte(chunk);
    }

    return ret;
}

int dsdiff_chunk_read_diti(dsdiff_chunk_t *chunk, uint64_t size, char **title) {
    return dsdiff_chunk_read_counted_text(chunk, size, title);
}

/* =============================================================================
 * ID3 Chunk (ID3 Tag Data)
 * ===========================================================================*/

int dsdiff_chunk_write_id3(dsdiff_chunk_t *chunk, uint8_t *tag_data, uint32_t tag_size) {
    uint64_t chunk_data_size;
    size_t actual_written;
    int ret;

    if (!chunk || (!tag_data && tag_size != 0)) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    chunk_data_size = (uint64_t)tag_size;

    ret = dsdiff_io_write_chunk_id(chunk, ID3_FOURCC);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    ret = dsdiff_io_write_uint64_be(chunk, chunk_data_size);
    if (ret != DSDIFF_SUCCESS || tag_size == 0) {
        return ret;
    }

    ret = dsdiff_io_write_bytes(chunk, tag_data, tag_size, &actual_written);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    if ((tag_size % 2) != 0) {
        ret = dsdiff_io_write_pad_byte(chunk);
    }

    return ret;
}

int dsdiff_chunk_read_blob(dsdiff_chunk_t *chunk, uint64_t size,
                           uint8_t **out_data, uint32_t *out_size) {
    uint8_t *data;
    int ret;

    if (!chunk || !out_data || !out_size) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    *out_data = NULL;
    *out_size = 0;

    if (size == 0) {
        return DSDIFF_SUCCESS;
    }

    if (size > INT32_MAX) {
        return DSDIFF_ERROR_INVALID_CHUNK;
    }

    data = (uint8_t *)sa_malloc((size_t)size);
    if (!data) {
        return DSDIFF_ERROR_OUT_OF_MEMORY;
    }

    ret = dsdiff_io_read_bytes(chunk, data, (size_t)size, NULL);
    if (ret != DSDIFF_SUCCESS) {
        sa_free(data);
        return ret;
    }

    *out_data = data;
    *out_size = (uint32_t)size;
    return DSDIFF_SUCCESS;
}

/* =============================================================================
 * Manufacturer Specific Chunk
 * ===========================================================================*/

int dsdiff_chunk_read_manf(dsdiff_chunk_t *chunk, uint64_t size, uint8_t *man_id,
                           uint8_t **data, uint32_t *data_size)
{
    int ret;

    if (!chunk || !man_id || !data || !data_size) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    if (size < 4) {
        return DSDIFF_ERROR_INVALID_CHUNK;
    }

    ret = dsdiff_io_read_bytes(chunk, man_id, 4, NULL);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    return dsdiff_chunk_read_blob(chunk, size - 4, data, data_size);
}

int dsdiff_chunk_write_manf(dsdiff_chunk_t *chunk, const uint8_t *man_id,
                            const uint8_t *data, uint32_t data_size)
{
    uint64_t chunk_size;
    size_t bytes_written;
    int ret;

    if (!chunk || !man_id) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    /* chunk_size = manID (4) + manData[] */
    chunk_size = 4 + (uint64_t)data_size;

    /* Write chunk ID 'MANF' */
    ret = dsdiff_io_write_chunk_id(chunk, MANF_FOURCC);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    /* Write chunk size */
    ret = dsdiff_io_write_uint64_be(chunk, chunk_size);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    /* Write manufacturer ID */
    ret = dsdiff_io_write_bytes(chunk, man_id, 4, &bytes_written);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    /* Write manufacturer data */
    if (data_size > 0 && data != NULL) {
        ret = dsdiff_io_write_bytes(chunk, data, data_size, &bytes_written);
        if (ret != DSDIFF_SUCCESS) {
            return ret;
        }
    }

    /* Write padding if data size is odd */
    if ((data_size % 2) != 0) {
        ret = dsdiff_io_write_pad_byte(chunk);
    }

    return ret;
}
