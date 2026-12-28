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

#include <libdsf/dsf.h>

#include "dsf_chunks.h"
#include "dsf_io.h"

#include <libsautil/compat.h>
#include <libsautil/reverse.h>
#include <libsautil/mem.h>

#include <string.h>

/* =============================================================================
 * Internal File Structure
 * ===========================================================================*/

struct dsf_s {
    dsf_chunk_t *io;
    dsf_file_mode_t mode;
    dsf_file_info_t info;

    /* ID3v2 tag, written by dsf_finalize() */
    uint8_t *metadata_buffer;
    uint64_t metadata_size;
    int metadata_error;     /* Why the tag of a file open for reading could not be loaded */

    /* One block group in file order: [Ch0 block][Ch1 block]...[ChN block].
     * Collects samples when writing, holds file data when reading.
     */
    uint8_t block_group[DSF_MAX_CHANNELS][DSF_BLOCK_SIZE_PER_CHANNEL];
    size_t bytes_buffered;  /* Bytes to write per channel (same for all) */
    int padded;             /* The last block group was filled up with zeros */

    /* The last block group read, as byte-interleaved output */
    uint8_t read_buffer[DSF_BLOCK_SIZE_PER_CHANNEL * DSF_MAX_CHANNELS];
    size_t read_buffer_pos;    /* Current read position in buffer */
    size_t read_buffer_valid;  /* Valid bytes in read buffer */
    uint64_t read_offset;      /* Output offset of the end of the read buffer */
    uint64_t read_size;        /* Output bytes the audio data can supply */

    /* First error of audio I/O, after which the file position is unknown */
    int io_error;
};

/* =============================================================================
 * Internal Helper Functions
 * ===========================================================================*/

/* Closes the file, if any, and returns the handle to its state after dsf_alloc() */
static int dsf_release(dsf_t *handle) {
    int ret = DSF_SUCCESS;

    if (handle->io) {
        ret = dsf_chunk_file_close(handle->io);
    }
    sa_free(handle->metadata_buffer);
    memset(handle, 0, sizeof(*handle));
    handle->mode = DSF_FILE_MODE_CLOSED;

    return ret;
}

static size_t dsf_block_group_size(const dsf_t *handle) {
    return (size_t)DSF_BLOCK_SIZE_PER_CHANNEL * handle->info.channel_count;
}

static uint64_t dsf_audio_end(const dsf_t *handle) {
    return handle->info.audio_data_offset + handle->info.audio_data_size;
}

/* A short last block group supplies only as much as its last channel has */
static uint64_t dsf_calculate_read_size(const dsf_t *handle) {
    const uint64_t channels = handle->info.channel_count;
    const uint64_t rest = handle->info.audio_data_size % dsf_block_group_size(handle);
    const uint64_t other_channels = (channels - 1) * DSF_BLOCK_SIZE_PER_CHANNEL;
    uint64_t size = handle->info.audio_data_size - rest;

    if (rest > other_channels) {
        size += (rest - other_channels) * channels;
    }

    return size;
}

static int dsf_read_file_structure(dsf_t *handle) {
    dsf_file_info_t *info = &handle->info;
    uint64_t file_size;
    uint64_t metadata_offset;
    uint64_t max_samples;
    int ret;

    ret = dsf_chunk_read_dsd_header(handle->io, &file_size, &metadata_offset);
    if (ret != DSF_SUCCESS) {
        return ret;
    }

    ret = dsf_chunk_read_fmt(handle->io, info);
    if (ret != DSF_SUCCESS) {
        return ret;
    }
    info->file_size = file_size;

    ret = dsf_chunk_read_data_header(handle->io, &info->audio_data_size, &info->audio_data_offset);
    if (ret != DSF_SUCCESS) {
        return ret;
    }
    handle->read_size = dsf_calculate_read_size(handle);

    if (info->bits_per_sample == DSF_BITS_PER_SAMPLE_1) {
        /* Bounded by the file size, so the product cannot overflow */
        max_samples = handle->read_size / info->channel_count * 8;
        if (info->sample_count == 0 || info->sample_count > max_samples) {
            info->sample_count = max_samples;
            info->duration_seconds = dsf_calculate_duration(info->sample_count,
                                                            info->sampling_frequency);
        }
    }

    ret = dsf_chunk_read_metadata(handle->io, metadata_offset, dsf_audio_end(handle),
                                  &handle->metadata_size, &handle->metadata_buffer);
    if (ret == DSF_SUCCESS) {
        info->metadata_offset = metadata_offset;
    } else if (ret != DSF_ERROR_NO_METADATA) {
        if (handle->mode == DSF_FILE_MODE_MODIFY) {
            /* Finalizing would silently drop it */
            return ret;
        }
        handle->metadata_error = ret;
    }

    return dsf_io_set_position(handle->io, info->audio_data_offset);
}

/* Writes the headers from handle->info and leaves the file position at the audio */
static int dsf_write_file_structure(dsf_t *handle) {
    int ret;

    ret = dsf_io_set_position(handle->io, 0);
    if (ret != DSF_SUCCESS) {
        return ret;
    }

    ret = dsf_chunk_write_dsd_header(handle->io, handle->info.file_size,
                                     handle->info.metadata_offset);
    if (ret != DSF_SUCCESS || handle->mode == DSF_FILE_MODE_MODIFY) {
        return ret;
    }

    ret = dsf_chunk_write_fmt(handle->io, &handle->info);
    if (ret != DSF_SUCCESS) {
        return ret;
    }

    return dsf_chunk_write_data_header(handle->io, handle->info.audio_data_size,
                                       &handle->info.audio_data_offset);
}

static int dsf_open_existing(dsf_t *handle, const char *filename, dsf_file_mode_t mode) {
    int ret;

    if (!handle || !filename) {
        return DSF_ERROR_INVALID_PARAMETER;
    }

    if (handle->mode != DSF_FILE_MODE_CLOSED) {
        return DSF_ERROR_ALREADY_OPEN;
    }

    ret = mode == DSF_FILE_MODE_MODIFY ? dsf_chunk_file_open_modify(&handle->io, filename)
                                       : dsf_chunk_file_open_read(&handle->io, filename);
    if (ret != DSF_SUCCESS) {
        return ret;
    }

    handle->mode = mode;
    ret = dsf_read_file_structure(handle);
    if (ret != DSF_SUCCESS) {
        dsf_release(handle);
    }

    return ret;
}

/* =============================================================================
 * File Lifecycle Operations
 * ===========================================================================*/

int dsf_alloc(dsf_t **handle) {
    if (!handle) {
        return DSF_ERROR_INVALID_PARAMETER;
    }

    *handle = (dsf_t *)sa_calloc(1, sizeof(dsf_t));

    return *handle ? DSF_SUCCESS : DSF_ERROR_OUT_OF_MEMORY;
}

int dsf_free(dsf_t *handle) {
    int ret;

    if (!handle) {
        return DSF_ERROR_INVALID_PARAMETER;
    }

    ret = dsf_release(handle);
    sa_free(handle);

    return ret;
}

int dsf_create(dsf_t *handle,
               const char *filename,
               uint32_t sample_rate,
               uint32_t channel_type,
               uint32_t channel_count,
               uint32_t bits_per_sample) {
    int ret;

    if (!handle || !filename) {
        return DSF_ERROR_INVALID_PARAMETER;
    }

    if (handle->mode != DSF_FILE_MODE_CLOSED) {
        return DSF_ERROR_ALREADY_OPEN;
    }

    /* Validate parameters */
    if (!dsf_is_valid_sample_rate(sample_rate)) {
        return DSF_ERROR_INVALID_SAMPLE_RATE;
    }
    if (!dsf_is_valid_channel_type(channel_type)) {
        return DSF_ERROR_INVALID_CHANNELS;
    }
    if (channel_count < 1 || channel_count > DSF_MAX_CHANNELS) {
        return DSF_ERROR_INVALID_CHANNELS;
    }
    if (!dsf_is_valid_bits_per_sample(bits_per_sample)) {
        return DSF_ERROR_INVALID_BIT_DEPTH;
    }

    /* Open chunk file for writing */
    ret = dsf_chunk_file_open_write(&handle->io, filename);
    if (ret != DSF_SUCCESS) {
        return ret;
    }

    handle->mode = DSF_FILE_MODE_WRITE;
    handle->info.format_version = DSF_FORMAT_VERSION;
    handle->info.format_id = DSF_FORMAT_DSD_RAW;
    handle->info.channel_type = channel_type;
    handle->info.channel_count = channel_count;
    handle->info.sampling_frequency = sample_rate;
    handle->info.bits_per_sample = bits_per_sample;
    handle->info.block_size_per_channel = DSF_BLOCK_SIZE_PER_CHANNEL;
    handle->info.bit_rate = dsf_calculate_bit_rate(channel_count, sample_rate, bits_per_sample);

    /* Sizes and sample count are filled in by dsf_finalize() */
    ret = dsf_write_file_structure(handle);
    if (ret != DSF_SUCCESS) {
        dsf_release(handle);
    }

    return ret;
}

int dsf_open(dsf_t *handle, const char *filename) {
    return dsf_open_existing(handle, filename, DSF_FILE_MODE_READ);
}

int dsf_open_modify(dsf_t *handle, const char *filename) {
    return dsf_open_existing(handle, filename, DSF_FILE_MODE_MODIFY);
}

/* Writes everything but the audio, and ends at the position for further audio I/O */
static int dsf_write_metadata_and_headers(dsf_t *handle) {
    uint64_t position;
    int ret;

    ret = dsf_io_set_position(handle->io, dsf_audio_end(handle));
    if (ret != DSF_SUCCESS) {
        return ret;
    }

    handle->info.metadata_offset = 0;
    if (handle->metadata_size > 0) {
        ret = dsf_chunk_write_metadata(handle->io,
                                        handle->metadata_buffer,
                                        handle->metadata_size,
                                        &handle->info.metadata_offset);
        if (ret != DSF_SUCCESS) {
            return ret;
        }
    }
    handle->info.file_size = dsf_audio_end(handle) + handle->metadata_size;

    ret = dsf_io_truncate(handle->io);
    if (ret != DSF_SUCCESS) {
        return ret;
    }

    ret = dsf_write_file_structure(handle);
    if (ret != DSF_SUCCESS) {
        return ret;
    }

    ret = dsf_io_flush(handle->io);
    if (ret != DSF_SUCCESS) {
        return ret;
    }

    /* Audio can still be appended, or read on in modify mode */
    position = handle->mode == DSF_FILE_MODE_WRITE
                   ? dsf_audio_end(handle)
                   : handle->info.audio_data_offset + handle->read_offset;
    return dsf_io_set_position(handle->io, position);
}

int dsf_finalize(dsf_t *handle) {
    int ret;

    if (!handle) {
        return DSF_ERROR_INVALID_PARAMETER;
    }

    if (handle->mode != DSF_FILE_MODE_WRITE && handle->mode != DSF_FILE_MODE_MODIFY) {
        return DSF_ERROR_INVALID_MODE;
    }

    if (handle->mode == DSF_FILE_MODE_WRITE) {
        ret = dsf_flush_audio_data(handle);
        if (ret != DSF_SUCCESS) {
            return ret;
        }
    }

    /* Success also restores the position after an earlier read error */
    handle->io_error = dsf_write_metadata_and_headers(handle);

    return handle->io_error;
}

int dsf_close(dsf_t *handle) {
    if (!handle) {
        return DSF_ERROR_INVALID_PARAMETER;
    }

    return dsf_release(handle);
}

int dsf_remove_file(dsf_t *handle) {
    char filename[DSF_MAX_STR_SIZE];
    int ret;

    if (!handle || !handle->io) {
        return DSF_ERROR_INVALID_PARAMETER;
    }

    /* Get filename before closing */
    ret = dsf_io_get_filename(handle->io, filename, sizeof(filename));
    if (ret != DSF_SUCCESS) {
        return ret;
    }

    /* Data that could not be written does not matter for a file that goes away */
    dsf_release(handle);

    return sa_unlink(filename) == 0 ? DSF_SUCCESS : DSF_ERROR_GENERIC;
}

/* =============================================================================
 * File Properties
 * ===========================================================================*/

int dsf_get_file_info(dsf_t *handle, dsf_file_info_t *info) {
    if (!handle || !info) {
        return DSF_ERROR_INVALID_PARAMETER;
    }

    if (handle->mode == DSF_FILE_MODE_CLOSED) {
        return DSF_ERROR_NOT_OPEN;
    }

    memcpy(info, &handle->info, sizeof(dsf_file_info_t));

    return DSF_SUCCESS;
}

int dsf_get_file_mode(dsf_t *handle, dsf_file_mode_t *mode) {
    if (!handle || !mode) {
        return DSF_ERROR_INVALID_PARAMETER;
    }

    *mode = handle->mode;

    return DSF_SUCCESS;
}

int dsf_get_filename(dsf_t *handle, char *filename, size_t buffer_size) {
    if (!handle || !filename) {
        return DSF_ERROR_INVALID_PARAMETER;
    }

    if (!handle->io) {
        return DSF_ERROR_NOT_OPEN;
    }

    return dsf_io_get_filename(handle->io, filename, buffer_size);
}

int dsf_get_channel_count(dsf_t *handle, uint32_t *channel_count) {
    if (!handle || !channel_count) {
        return DSF_ERROR_INVALID_PARAMETER;
    }

    if (handle->mode == DSF_FILE_MODE_CLOSED) {
        return DSF_ERROR_NOT_OPEN;
    }

    *channel_count = handle->info.channel_count;

    return DSF_SUCCESS;
}

int dsf_get_channel_type(dsf_t *handle, uint32_t *channel_type) {
    if (!handle || !channel_type) {
        return DSF_ERROR_INVALID_PARAMETER;
    }

    if (handle->mode == DSF_FILE_MODE_CLOSED) {
        return DSF_ERROR_NOT_OPEN;
    }

    *channel_type = handle->info.channel_type;

    return DSF_SUCCESS;
}

int dsf_get_bits_per_sample(dsf_t *handle, uint32_t *bits_per_sample) {
    if (!handle || !bits_per_sample) {
        return DSF_ERROR_INVALID_PARAMETER;
    }

    if (handle->mode == DSF_FILE_MODE_CLOSED) {
        return DSF_ERROR_NOT_OPEN;
    }

    *bits_per_sample = handle->info.bits_per_sample;

    return DSF_SUCCESS;
}

int dsf_get_sample_rate(dsf_t *handle, uint32_t *sample_rate) {
    if (!handle || !sample_rate) {
        return DSF_ERROR_INVALID_PARAMETER;
    }

    if (handle->mode == DSF_FILE_MODE_CLOSED) {
        return DSF_ERROR_NOT_OPEN;
    }

    *sample_rate = handle->info.sampling_frequency;

    return DSF_SUCCESS;
}

int dsf_get_sample_count(dsf_t *handle, uint64_t *sample_count) {
    if (!handle || !sample_count) {
        return DSF_ERROR_INVALID_PARAMETER;
    }

    if (handle->mode == DSF_FILE_MODE_CLOSED) {
        return DSF_ERROR_NOT_OPEN;
    }

    *sample_count = handle->info.sample_count;

    return DSF_SUCCESS;
}

int dsf_get_audio_data_size(dsf_t *handle, uint64_t *data_size) {
    if (!handle || !data_size) {
        return DSF_ERROR_INVALID_PARAMETER;
    }

    if (handle->mode == DSF_FILE_MODE_CLOSED) {
        return DSF_ERROR_NOT_OPEN;
    }

    *data_size = handle->info.audio_data_size;

    return DSF_SUCCESS;
}

int dsf_get_file_size(dsf_t *handle, uint64_t *file_size) {
    if (!handle || !file_size) {
        return DSF_ERROR_INVALID_PARAMETER;
    }

    if (handle->mode == DSF_FILE_MODE_CLOSED) {
        return DSF_ERROR_NOT_OPEN;
    }

    *file_size = handle->info.file_size;

    return DSF_SUCCESS;
}

int dsf_get_duration(dsf_t *handle, double *duration) {
    if (!handle || !duration) {
        return DSF_ERROR_INVALID_PARAMETER;
    }

    if (handle->mode == DSF_FILE_MODE_CLOSED) {
        return DSF_ERROR_NOT_OPEN;
    }

    *duration = handle->info.duration_seconds;

    return DSF_SUCCESS;
}

/* =============================================================================
 * Audio Data I/O
 * ===========================================================================*/

static int dsf_check_readable(const dsf_t *handle) {
    if (!handle) {
        return DSF_ERROR_INVALID_PARAMETER;
    }

    if (handle->mode != DSF_FILE_MODE_READ && handle->mode != DSF_FILE_MODE_MODIFY) {
        return DSF_ERROR_INVALID_MODE;
    }

    return DSF_SUCCESS;
}

/* Reads the next block group and converts it to byte-interleaved, MSB-first output */
static int dsf_read_block_group(dsf_t *handle) {
    const uint32_t channel_count = handle->info.channel_count;
    size_t file_bytes = dsf_block_group_size(handle);
    size_t valid = file_bytes;
    int ret;

    if (handle->io_error != DSF_SUCCESS) {
        return handle->io_error;
    }

    if (handle->read_offset >= handle->read_size) {
        return DSF_ERROR_END_OF_DATA;
    }

    if (valid > handle->read_size - handle->read_offset) {
        valid = (size_t)(handle->read_size - handle->read_offset);
        file_bytes = (size_t)(handle->info.audio_data_size - handle->read_offset);
    }

    ret = dsf_io_read_bytes(handle->io, handle->block_group[0], file_bytes);
    if (ret != DSF_SUCCESS) {
        handle->io_error = ret;
        return ret;
    }

    for (size_t i = 0; i < valid / channel_count; i++) {
        for (uint32_t ch = 0; ch < channel_count; ch++) {
            handle->read_buffer[i * channel_count + ch] = ff_reverse[handle->block_group[ch][i]];
        }
    }

    handle->read_buffer_pos = 0;
    handle->read_buffer_valid = valid;
    handle->read_offset += valid;

    return DSF_SUCCESS;
}

int dsf_read_audio_data(dsf_t *handle,
                        uint8_t *buffer,
                        size_t num_bytes,
                        size_t *bytes_read) {
    size_t total_read = 0;
    int ret;

    if (!buffer || !bytes_read) {
        return DSF_ERROR_INVALID_PARAMETER;
    }

    *bytes_read = 0;

    ret = dsf_check_readable(handle);
    if (ret != DSF_SUCCESS) {
        return ret;
    }

    while (total_read < num_bytes) {
        size_t available = handle->read_buffer_valid - handle->read_buffer_pos;
        size_t to_copy = num_bytes - total_read;

        if (available == 0) {
            ret = dsf_read_block_group(handle);
            if (ret == DSF_ERROR_END_OF_DATA && total_read > 0) {
                break;
            }
            if (ret != DSF_SUCCESS) {
                *bytes_read = total_read;
                return ret;
            }
            continue;
        }

        if (to_copy > available) {
            to_copy = available;
        }
        memcpy(&buffer[total_read], &handle->read_buffer[handle->read_buffer_pos], to_copy);
        handle->read_buffer_pos += to_copy;
        total_read += to_copy;
    }

    *bytes_read = total_read;
    return DSF_SUCCESS;
}

static int dsf_write_block_group(dsf_t *handle) {
    const size_t size = dsf_block_group_size(handle);

    handle->io_error = dsf_io_write_bytes(handle->io, handle->block_group[0], size);
    if (handle->io_error == DSF_SUCCESS) {
        handle->info.audio_data_size += size;
        handle->bytes_buffered = 0;
    }

    return handle->io_error;
}

int dsf_write_audio_data(dsf_t *handle,
                         const uint8_t *buffer,
                         size_t num_bytes,
                         size_t *bytes_written) {
    size_t remaining;
    uint32_t channel_count;
    int ret;

    if (!handle || !buffer || !bytes_written) {
        return DSF_ERROR_INVALID_PARAMETER;
    }

    *bytes_written = 0;

    if (handle->mode != DSF_FILE_MODE_WRITE) {
        return DSF_ERROR_INVALID_MODE;
    }

    if (handle->io_error != DSF_SUCCESS) {
        return handle->io_error;
    }

    /* Zeros are only allowed at the very end of the audio */
    if (handle->padded) {
        return DSF_ERROR_OPERATION_NOT_ALLOWED;
    }

    channel_count = handle->info.channel_count;
    if (num_bytes % channel_count != 0) {
        return DSF_ERROR_INVALID_PARAMETER;
    }

    remaining = num_bytes / channel_count;
    while (remaining > 0) {
        size_t count = DSF_BLOCK_SIZE_PER_CHANNEL - handle->bytes_buffered;
        if (count > remaining) {
            count = remaining;
        }

        /* De-interleave and convert to LSB-first */
        for (uint32_t ch = 0; ch < channel_count; ch++) {
            uint8_t *block = &handle->block_group[ch][handle->bytes_buffered];
            for (size_t i = 0; i < count; i++) {
                block[i] = ff_reverse[buffer[i * channel_count + ch]];
            }
        }
        buffer += count * channel_count;
        remaining -= count;
        handle->bytes_buffered += count;

        if (handle->bytes_buffered == DSF_BLOCK_SIZE_PER_CHANNEL) {
            ret = dsf_write_block_group(handle);
            if (ret != DSF_SUCCESS) {
                return ret;
            }
            *bytes_written += dsf_block_group_size(handle);
        }
    }

    handle->info.sample_count += (uint64_t)(num_bytes / channel_count) *
                                 (handle->info.bits_per_sample == DSF_BITS_PER_SAMPLE_1 ? 8 : 1);
    handle->info.duration_seconds = dsf_calculate_duration(
        handle->info.sample_count,
        handle->info.sampling_frequency);

    return DSF_SUCCESS;
}

int dsf_flush_audio_data(dsf_t *handle) {
    if (!handle) {
        return DSF_ERROR_INVALID_PARAMETER;
    }

    if (handle->mode != DSF_FILE_MODE_WRITE) {
        return DSF_ERROR_INVALID_MODE;
    }

    if (handle->io_error != DSF_SUCCESS || handle->bytes_buffered == 0) {
        return handle->io_error;
    }

    for (uint32_t ch = 0; ch < handle->info.channel_count; ch++) {
        memset(&handle->block_group[ch][handle->bytes_buffered], 0,
               DSF_BLOCK_SIZE_PER_CHANNEL - handle->bytes_buffered);
    }
    handle->padded = 1;

    return dsf_write_block_group(handle);
}

/* Moves to an offset in the byte-interleaved output */
static int dsf_seek_output(dsf_t *handle, uint64_t offset) {
    /* A block group takes the same range in the file as in the output */
    const size_t in_group = (size_t)(offset % dsf_block_group_size(handle));
    int ret;

    handle->read_offset = offset - in_group;
    handle->read_buffer_pos = 0;
    handle->read_buffer_valid = 0;
    handle->io_error = dsf_io_set_position(handle->io,
                                           handle->info.audio_data_offset + handle->read_offset);
    if (handle->io_error != DSF_SUCCESS || in_group == 0) {
        return handle->io_error;
    }

    ret = dsf_read_block_group(handle);
    if (ret == DSF_SUCCESS) {
        handle->read_buffer_pos = in_group;
    }

    return ret;
}

int dsf_seek_to_audio_start(dsf_t *handle) {
    return dsf_seek_audio_data(handle, 0, DSF_SEEK_SET);
}

int dsf_seek_audio_data(dsf_t *handle,
                        int64_t byte_offset,
                        dsf_seek_dir_t origin) {
    uint64_t base;
    uint64_t distance;
    int ret;

    ret = dsf_check_readable(handle);
    if (ret != DSF_SUCCESS) {
        return ret;
    }

    switch (origin) {
        case DSF_SEEK_SET:
            base = 0;
            break;

        case DSF_SEEK_CUR:
            ret = dsf_get_audio_position(handle, &base);
            if (ret != DSF_SUCCESS) {
                return ret;
            }
            break;

        case DSF_SEEK_END:
            base = handle->read_size;
            break;

        default:
            return DSF_ERROR_INVALID_PARAMETER;
    }

    if (byte_offset >= 0) {
        distance = (uint64_t)byte_offset;
        base = distance > handle->read_size - base ? handle->read_size : base + distance;
    } else {
        distance = 0 - (uint64_t)byte_offset;
        base = distance > base ? 0 : base - distance;
    }

    return dsf_seek_output(handle, base);
}

int dsf_get_audio_position(dsf_t *handle, uint64_t *position) {
    int ret;

    if (!position) {
        return DSF_ERROR_INVALID_PARAMETER;
    }

    ret = dsf_check_readable(handle);
    if (ret != DSF_SUCCESS) {
        return ret;
    }

    *position = handle->read_offset - (handle->read_buffer_valid - handle->read_buffer_pos);

    return DSF_SUCCESS;
}

/* =============================================================================
 * Metadata Operations
 * ===========================================================================*/

int dsf_has_metadata(dsf_t *handle, int *has_metadata) {
    if (!handle || !has_metadata) {
        return DSF_ERROR_INVALID_PARAMETER;
    }

    if (handle->mode == DSF_FILE_MODE_CLOSED) {
        return DSF_ERROR_NOT_OPEN;
    }

    *has_metadata = (handle->metadata_buffer != NULL && handle->metadata_size > 0) ? 1 : 0;

    return DSF_SUCCESS;
}

int dsf_get_metadata_size(dsf_t *handle, uint64_t *metadata_size) {
    if (!handle || !metadata_size) {
        return DSF_ERROR_INVALID_PARAMETER;
    }

    if (handle->mode == DSF_FILE_MODE_CLOSED) {
        return DSF_ERROR_NOT_OPEN;
    }

    *metadata_size = handle->metadata_size;

    return DSF_SUCCESS;
}

int dsf_read_metadata(dsf_t *handle, uint8_t **buffer, uint64_t *size) {
    uint8_t *metadata_copy;
    size_t size_to_alloc;

    if (!handle || !buffer || !size) {
        return DSF_ERROR_INVALID_PARAMETER;
    }

    if (handle->mode == DSF_FILE_MODE_CLOSED) {
        return DSF_ERROR_NOT_OPEN;
    }

    if (handle->metadata_error != DSF_SUCCESS) {
        return handle->metadata_error;
    }

    if (!handle->metadata_buffer || handle->metadata_size == 0) {
        return DSF_ERROR_NO_METADATA;
    }

    /* Safe cast to size_t */
    if (dsf_uint64_to_sizet(handle->metadata_size, &size_to_alloc)) {
        return DSF_ERROR_INVALID_METADATA;
    }

    /* Allocate copy of metadata */
    metadata_copy = (uint8_t *)sa_malloc(size_to_alloc);
    if (!metadata_copy) {
        return DSF_ERROR_OUT_OF_MEMORY;
    }

    memcpy(metadata_copy, handle->metadata_buffer, size_to_alloc);

    *buffer = metadata_copy;
    *size = handle->metadata_size;

    return DSF_SUCCESS;
}

int dsf_write_metadata(dsf_t *handle, const uint8_t *buffer, uint64_t size) {
    uint8_t *new_buffer;
    size_t size_to_alloc;

    if (!handle || !buffer || size == 0) {
        return DSF_ERROR_INVALID_PARAMETER;
    }

    if (handle->mode != DSF_FILE_MODE_WRITE && handle->mode != DSF_FILE_MODE_MODIFY) {
        return DSF_ERROR_INVALID_MODE;
    }

    /* Validate metadata size is reasonable */
    if (size > DSF_MAX_REASONABLE_METADATA_SIZE) {
        return DSF_ERROR_INVALID_METADATA;
    }

    /* Safe cast to size_t */
    if (dsf_uint64_to_sizet(size, &size_to_alloc)) {
        return DSF_ERROR_INVALID_METADATA;
    }

    /* Allocate new buffer */
    new_buffer = (uint8_t *)sa_malloc(size_to_alloc);
    if (!new_buffer) {
        return DSF_ERROR_OUT_OF_MEMORY;
    }

    memcpy(new_buffer, buffer, size_to_alloc);

    sa_free(handle->metadata_buffer);
    handle->metadata_buffer = new_buffer;
    handle->metadata_size = size;

    return DSF_SUCCESS;
}

/* =============================================================================
 * Utility Functions
 * ===========================================================================*/

int dsf_validate(dsf_t *handle) {
    uint64_t position;
    int result;
    int ret;

    if (!handle) {
        return DSF_ERROR_INVALID_PARAMETER;
    }

    if (handle->mode == DSF_FILE_MODE_CLOSED) {
        return DSF_ERROR_NOT_OPEN;
    }

    ret = dsf_check_readable(handle);
    if (ret != DSF_SUCCESS) {
        return ret;
    }

    ret = dsf_io_get_position(handle->io, &position);
    if (ret != DSF_SUCCESS) {
        return ret;
    }

    result = dsf_chunk_validate_file(handle->io);
    ret = dsf_io_set_position(handle->io, position);

    return result != DSF_SUCCESS ? result : ret;
}

const char* dsf_error_string(int error_code) {
    switch (error_code) {
        case DSF_SUCCESS:
            return "Success";

        /* File state errors */
        case DSF_ERROR_ALREADY_OPEN:
            return "File already open";
        case DSF_ERROR_NOT_OPEN:
            return "File not open";
        case DSF_ERROR_OPEN_READ:
            return "File is open for reading";
        case DSF_ERROR_OPEN_WRITE:
            return "File is open for writing";

        /* File format errors */
        case DSF_ERROR_INVALID_FILE:
            return "Invalid DSF file";
        case DSF_ERROR_INVALID_CHUNK:
            return "Invalid chunk structure";
        case DSF_ERROR_INVALID_DSF:
            return "Invalid DSF format";
        case DSF_ERROR_INVALID_VERSION:
            return "Invalid DSF version";
        case DSF_ERROR_UNSUPPORTED_COMPRESSION:
            return "Unsupported compression";
        case DSF_ERROR_UNEXPECTED_EOF:
            return "Unexpected end of file";

        /* I/O errors */
        case DSF_ERROR_READ:
            return "Read error";
        case DSF_ERROR_WRITE:
            return "Write error";
        case DSF_ERROR_SEEK:
            return "Seek error";
        case DSF_ERROR_END_OF_DATA:
            return "End of sound data reached";
        case DSF_ERROR_MAX_FILE_SIZE:
            return "Maximum file size exceeded";
        case DSF_ERROR_FILE_NOT_FOUND:
            return "File not found";
        case DSF_ERROR_CANNOT_CREATE_FILE:
            return "Cannot create file";
        case DSF_ERROR_CONVERSION_FAILED:
            return "String conversion failed";
        case DSF_ERROR_GENERIC:
            return "Generic error";

        /* Data errors */
        case DSF_ERROR_NO_CHANNEL_INFO:
            return "No channel information";
        case DSF_ERROR_INVALID_CHANNELS:
            return "Invalid number of channels";
        case DSF_ERROR_CHANNELS_INCORRECT:
            return "Channel identifiers incorrect";
        case DSF_ERROR_INVALID_SAMPLE_RATE:
            return "Invalid sample rate";
        case DSF_ERROR_INVALID_BIT_DEPTH:
            return "Invalid bits per sample";
        case DSF_ERROR_INVALID_BLOCK_SIZE:
            return "Invalid block size";

        /* Operation errors */
        case DSF_ERROR_INVALID_ARG:
            return "Invalid argument";
        case DSF_ERROR_OUT_OF_MEMORY:
            return "Out of memory";
        case DSF_ERROR_BUFFER_TOO_SMALL:
            return "Buffer too small";
        case DSF_ERROR_INVALID_MODE:
            return "Invalid file mode";
        case DSF_ERROR_OPERATION_NOT_ALLOWED:
            return "Operation not allowed in current state";

        /* Metadata errors */
        case DSF_ERROR_NO_METADATA:
            return "No metadata";
        case DSF_ERROR_INVALID_METADATA:
            return "Invalid metadata";

        default:
            return "Unknown error";
    }
}

/* =============================================================================
 * Format Conversion Functions
 * ===========================================================================*/

int dsf_convert_dsd_to_block_interleaved(const uint8_t *dsdiff_data,
                                         uint8_t *dsf_data,
                                         size_t dsdiff_size,
                                         uint32_t channel_count,
                                         size_t *dsf_size) {
    size_t bytes_per_channel, blocks, block, ch, i;

    if (!dsdiff_data || !dsf_data || !dsf_size || channel_count == 0 ||
        dsdiff_size % channel_count != 0) {
        return DSF_ERROR_INVALID_PARAMETER;
    }
    bytes_per_channel = dsdiff_size / channel_count;
    blocks = bytes_per_channel / DSF_BLOCK_SIZE_PER_CHANNEL +
             (bytes_per_channel % DSF_BLOCK_SIZE_PER_CHANNEL != 0);
    if (blocks > SIZE_MAX / DSF_BLOCK_SIZE_PER_CHANNEL / channel_count) {
        return DSF_ERROR_INVALID_PARAMETER;
    }

    for (block = 0; block < blocks; block++) {
        const size_t first = block * DSF_BLOCK_SIZE_PER_CHANNEL;
        const size_t left = bytes_per_channel - first;
        const size_t count = left < DSF_BLOCK_SIZE_PER_CHANNEL ? left : DSF_BLOCK_SIZE_PER_CHANNEL;

        for (ch = 0; ch < channel_count; ch++) {
            const uint8_t *in = dsdiff_data + first * channel_count + ch;
            uint8_t *out = dsf_data + first * channel_count + ch * DSF_BLOCK_SIZE_PER_CHANNEL;

            for (i = 0; i < count; i++) {
                out[i] = ff_reverse[in[i * channel_count]];
            }
            memset(out + count, 0, DSF_BLOCK_SIZE_PER_CHANNEL - count);
        }
    }
    *dsf_size = blocks * DSF_BLOCK_SIZE_PER_CHANNEL * channel_count;
    return DSF_SUCCESS;
}

int dsf_convert_dsd_to_byte_interleaved(const uint8_t *dsf_data,
                                        uint8_t *dsdiff_data,
                                        size_t dsf_size,
                                        uint32_t channel_count,
                                        size_t *dsdiff_size) {
    size_t group_size, group, ch, i;

    if (!dsf_data || !dsdiff_data || !dsdiff_size || channel_count == 0 ||
        dsf_size % DSF_BLOCK_SIZE_PER_CHANNEL != 0 ||
        dsf_size / DSF_BLOCK_SIZE_PER_CHANNEL % channel_count != 0) {
        return DSF_ERROR_INVALID_PARAMETER;
    }
    group_size = (size_t)channel_count * DSF_BLOCK_SIZE_PER_CHANNEL;

    for (group = 0; group < dsf_size; group += group_size) {
        for (ch = 0; ch < channel_count; ch++) {
            const uint8_t *in = dsf_data + group + ch * DSF_BLOCK_SIZE_PER_CHANNEL;
            uint8_t *out = dsdiff_data + group + ch;

            for (i = 0; i < DSF_BLOCK_SIZE_PER_CHANNEL; i++) {
                out[i * channel_count] = ff_reverse[in[i]];
            }
        }
    }
    *dsdiff_size = dsf_size;
    return DSF_SUCCESS;
}
