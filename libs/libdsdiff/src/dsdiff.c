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
#include "dsdiff_markers.h"
#include "dsdiff_io.h"

#include <libsautil/mem.h>

#include <stdlib.h>
#include <string.h>

/**
 * @brief Internal DSDIFF file handle structure
 *
 * This structure maintains all state for reading/writing DSDIFF files.
 * Fields are grouped by functional area for clarity.
 */
struct dsdiff_s {

    /* =========================================================================
     * File State
     * ======================================================================= */

    dsdiff_chunk_t *io;                 /**< I/O handle for file operations */
    dsdiff_file_mode_t mode;            /**< Current file mode (read/write/modify) */
    uint32_t format_version;            /**< DSDIFF format version (e.g., 0x01050000) */

    /* =========================================================================
     * Audio Format (PROP/SND chunk)
     * ======================================================================= */

    uint16_t channel_count;             /**< Number of audio channels */
    dsdiff_channel_id_t *channel_ids;   /**< Array of channel identifiers */
    uint32_t sample_rate;               /**< Sample rate in Hz (e.g., 2822400) */

    uint64_t sample_frame_count;        /**< Current number of sample frames written */

    /* =========================================================================
     * Sound Data Positions
     * ======================================================================= */

    uint64_t sound_chunk_pos;           /**< File position: DSD or DST chunk */
    uint64_t sound_data_size;           /**< Data size of the DSD or DST chunk */
    uint64_t sound_data_start_pos;      /**< File position: first sample or DST frame */
    uint64_t sound_data_end_pos;        /**< File position: end of the DSD or DST chunk data */

    /* =========================================================================
     * Optional Metadata: Timecode (ABSS chunk)
     * ======================================================================= */

    int has_timecode;                   /**< Flag: timecode present */
    dsdiff_timecode_t start_timecode;   /**< Absolute start time */
    uint64_t timecode_chunk_pos;        /**< File position: ABSS chunk */

    /* =========================================================================
     * Optional Metadata: Loudspeaker Config (LSCO chunk)
     * ======================================================================= */

    int has_loudspeaker_config;         /**< Flag: loudspeaker config present */
    dsdiff_loudspeaker_config_t loudspeaker_config; /**< Speaker configuration */
    uint64_t loudspeaker_chunk_pos;     /**< File position: LSCO chunk */

    /* =========================================================================
     * Optional Metadata: Comments (COMT chunk)
     * ======================================================================= */

    uint16_t comment_count;             /**< Number of comments */
    dsdiff_comment_t *comments;         /**< Array of comment structures */
    uint64_t comment_chunk_pos;         /**< File position: COMT chunk */

    /* =========================================================================
     * Optional Metadata: ID3 Tags
     * ======================================================================= */

    uint32_t id3_tag_size;              /**< Size of ID3 tag data */
    uint8_t *id3_tag;                   /**< Raw ID3 tag data */
    uint64_t id3_chunk_pos;             /**< File position: ID3 chunk */

    /* =========================================================================
     * Per-Track ID3 Tags (Edit Master mode)
     * ======================================================================= */

    uint32_t track_id3_count;           /**< Number of per-track ID3 tags */
    uint8_t **track_id3_tags;           /**< Array of raw ID3 tag data */
    uint32_t *track_id3_sizes;          /**< Array of ID3 tag sizes */
    uint32_t locked_track_id3_count;    /**< Leading tags stored before the sound data */

    /* =========================================================================
     * Optional Metadata: Manufacturer Data (MANF chunk)
     * ======================================================================= */

    int has_manufacturer;               /**< Flag: manufacturer data present */
    uint8_t manufacturer_id[4];         /**< 4-byte manufacturer identifier */
    uint32_t manufacturer_data_size;    /**< Size of manufacturer data */
    uint8_t *manufacturer_data;         /**< Raw manufacturer data */
    uint64_t manufacturer_chunk_pos;    /**< File position: MANF chunk */

    /* =========================================================================
     * Optional Metadata: Disc Info (DIIN container)
     * ======================================================================= */

    char *disc_artist;                  /**< Disc artist string (DIAR), NULL if absent */
    char *disc_title;                   /**< Disc title string (DITI), NULL if absent */
    char *emid;                         /**< Edited Master ID string, NULL if absent */

    uint64_t diin_chunk_pos;            /**< File position: DIIN chunk header */

    /* =========================================================================
     * Markers (MARK chunks inside DIIN)
     * ======================================================================= */

    dsdiff_marker_list_t markers;       /**< List of DSD markers */

    /* =========================================================================
     * DST Compression (DST container)
     * ======================================================================= */

    int is_dst_format;                  /**< Flag: file uses DST compression */
    uint32_t dst_frame_count;           /**< Number of DST frames */
    uint16_t dst_frame_rate;            /**< DST frame rate (typically 75 fps) */

    int has_crc;                        /**< Flag: CRC data present */
    uint32_t crc_size;                  /**< Size of CRC data */

    /* =========================================================================
     * DST Index (DSTI chunk)
     * ======================================================================= */

    int has_index;                      /**< Flag: index chunk present */
    uint32_t index_capacity;            /**< Allocated entries while writing */
    dsdiff_index_t *indexes;            /**< Frame index, NULL until written or loaded */
    dsdiff_chunk_info_t index_chunk;    /**< DSTI chunk in the file */

    /* =========================================================================
     * Chunk Position Cache (for modification)
     * ======================================================================= */

    uint64_t channel_chunk_pos;         /**< File position: CHNL chunk */
    int channel_ids_changed;            /**< Flag: CHNL chunk needs rewriting */
};

/* Initialization / Cleanup */
static void dsdiff_init_handle(dsdiff_t *handle);
static int dsdiff_release_handle(dsdiff_t *handle);

/* Parsing (Read) */
static int dsdiff_parse_file(dsdiff_t *handle);
static int dsdiff_parse_frm8(dsdiff_t *handle, uint64_t end);
static int dsdiff_parse_prop(dsdiff_t *handle, const dsdiff_chunk_info_t *prop);
static int dsdiff_parse_dst(dsdiff_t *handle, const dsdiff_chunk_info_t *dst);
static int dsdiff_parse_diin(dsdiff_t *handle, const dsdiff_chunk_info_t *diin);
static int dsdiff_read_index(dsdiff_t *handle);

/* Writing */
static int dsdiff_write_diin(dsdiff_t *handle);
static int dsdiff_write_metadata(dsdiff_t *handle);
static int dsdiff_update_headers(dsdiff_t *handle);

/* Validation */
static int dsdiff_is_chunk_writable(const dsdiff_t *handle, uint64_t position);
static int dsdiff_verify_metadata_writable(const dsdiff_t *handle, uint64_t position);

/* Utilities */
static void dsdiff_timecode_normalize(dsdiff_timecode_t *timecode,
                                      uint32_t sample_rate);

/**
 * @brief Set default channel IDs based on channel count
 *
 * Sets standard channel configurations for common layouts:
 * - 2 channels: Stereo (SLFT, SRGT)
 * - 5 channels: 5.0 surround (MLFT, MRGT, C, LS, RS)
 * - 6 channels: 5.1 surround (MLFT, MRGT, C, LFE, LS, RS)
 *
 * For other channel counts, uses generic channel IDs.
 *
 * @param handle File handle
 * @param channel_count Number of channels
 * @return 0 on success, negative error code on failure
 */
static int dsdiff_set_default_channel_ids(dsdiff_t *handle, uint16_t channel_count) {
    int i;

    if (!handle) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    /* Free existing channel IDs if present */
    if (handle->channel_ids != NULL) {
        sa_free(handle->channel_ids);
        handle->channel_ids = NULL;
    }

    handle->channel_count = channel_count;
    handle->channel_ids = (dsdiff_channel_id_t *)sa_malloc(
        channel_count * sizeof(dsdiff_channel_id_t));
    if (handle->channel_ids == NULL) {
        return DSDIFF_ERROR_OUT_OF_MEMORY;
    }

    /* Set default channel IDs based on channel count */
    switch (channel_count) {
        case 2:
            /* Stereo */
            handle->channel_ids[0] = DSDIFF_CHAN_SLFT;
            handle->channel_ids[1] = DSDIFF_CHAN_SRGT;
            break;
        case 5:
            /* 5.0 surround */
            handle->channel_ids[0] = DSDIFF_CHAN_MLFT;
            handle->channel_ids[1] = DSDIFF_CHAN_MRGT;
            handle->channel_ids[2] = DSDIFF_CHAN_C;
            handle->channel_ids[3] = DSDIFF_CHAN_LS;
            handle->channel_ids[4] = DSDIFF_CHAN_RS;
            break;
        case 6:
            /* 5.1 surround */
            handle->channel_ids[0] = DSDIFF_CHAN_MLFT;
            handle->channel_ids[1] = DSDIFF_CHAN_MRGT;
            handle->channel_ids[2] = DSDIFF_CHAN_C;
            handle->channel_ids[3] = DSDIFF_CHAN_LFE;
            handle->channel_ids[4] = DSDIFF_CHAN_LS;
            handle->channel_ids[5] = DSDIFF_CHAN_RS;
            break;
        default:
            /* For other channel counts, use generic mono channel IDs */
            for (i = 0; i < channel_count; i++) {
                handle->channel_ids[i] = DSDIFF_CHAN_C;
            }
            break;
    }

    return DSDIFF_SUCCESS;
}

/* =============================================================================
 * File Lifecycle Operations
 * ===========================================================================*/

int dsdiff_new(dsdiff_t **handle) {
    dsdiff_t *new_handle;

    if (!handle) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    new_handle = (dsdiff_t *)sa_malloc(sizeof(dsdiff_t));
    if (!new_handle) {
        return DSDIFF_ERROR_OUT_OF_MEMORY;
    }

    dsdiff_init_handle(new_handle);
    *handle = new_handle;

    return DSDIFF_SUCCESS;
}

int dsdiff_create(dsdiff_t *handle,
                  const char *filename,
                  dsdiff_audio_type_t file_type,
                  uint16_t channel_count,
                  uint16_t sample_bits,
                  uint32_t sample_rate) {
    int ret;
    uint64_t prop_chunk_pos = 0;
    uint64_t frte_chunk_pos = 0;

    /*
     * Parameter validation
     */
    if (!handle || !filename) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    if ((channel_count < 1) || (channel_count > DSDIFF_MAX_CHANNELS)) {
        return DSDIFF_ERROR_INVALID_CHANNELS;
    }

    if (sample_bits != 1) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    if (file_type != DSDIFF_AUDIO_DSD && file_type != DSDIFF_AUDIO_DST) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    if (sample_rate < DSDIFF_SAMPLE_FREQ_1FS) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    if (filename[0] == '\0') {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    if (handle->mode != DSDIFF_FILE_MODE_CLOSED) {
        return DSDIFF_ERROR_ALREADY_OPEN;
    }

    handle->is_dst_format = (file_type == DSDIFF_AUDIO_DST);
    handle->sample_rate = sample_rate;

    /*
     * Set default channel IDs based on channel count.
     * This sets up standard speaker configurations for common layouts.
     */
    ret = dsdiff_set_default_channel_ids(handle, channel_count);
    if (ret != DSDIFF_SUCCESS) {
        goto cleanup;
    }

    /*
     * Create file for writing.
     */
    ret = dsdiff_chunk_file_open(&handle->io, filename, DSDIFF_FILE_MODE_WRITE);
    if (ret != DSDIFF_SUCCESS) {
        goto cleanup;
    }

    handle->mode = DSDIFF_FILE_MODE_WRITE;

    /* Sizes of the containers are filled in once they are known */
    ret = dsdiff_chunk_write_frm8_header(handle->io, 0);
    if (ret != DSDIFF_SUCCESS) {
        goto cleanup;
    }

    /* Format version chunk - identifies DSDIFF specification version */
    ret = dsdiff_chunk_write_fver(handle->io, handle->format_version);
    if (ret != DSDIFF_SUCCESS) {
        goto cleanup;
    }

    /*
     * Write PROP (Property) chunk containing audio format properties.
     * Sub-chunks: FS (sample rate), CHNL (channels), CMPR (compression),
     *             ABSS (timecode, optional), LSCO (loudspeaker config, optional)
     */
    ret = dsdiff_io_get_position(handle->io, &prop_chunk_pos);
    if (ret != DSDIFF_SUCCESS) {
        goto cleanup;
    }

    ret = dsdiff_chunk_write_prop_header(handle->io, 0);
    if (ret != DSDIFF_SUCCESS) {
        goto cleanup;
    }

    ret = dsdiff_chunk_write_fs(handle->io, sample_rate);
    if (ret != DSDIFF_SUCCESS) {
        goto cleanup;
    }

    /* Save channel chunk position for potential later modification */
    ret = dsdiff_io_get_position(handle->io, &handle->channel_chunk_pos);
    if (ret != DSDIFF_SUCCESS) {
        goto cleanup;
    }

    ret = dsdiff_chunk_write_chnl(handle->io, channel_count, handle->channel_ids);
    if (ret != DSDIFF_SUCCESS) {
        goto cleanup;
    }

    /* Compression type determines audio data format (DSD raw vs DST encoded) */
    if (file_type == DSDIFF_AUDIO_DSD) {
        ret = dsdiff_chunk_write_cmpr(handle->io, DSDIFF_AUDIO_DSD, "not compressed");
    } else {
        ret = dsdiff_chunk_write_cmpr(handle->io, DSDIFF_AUDIO_DST, "DST Encoded");
    }
    if (ret != DSDIFF_SUCCESS) {
        goto cleanup;
    }

    /* Optional ABSS chunk for absolute start time (timecode) */
    ret = dsdiff_io_get_position(handle->io, &handle->timecode_chunk_pos);
    if (ret != DSDIFF_SUCCESS) {
        goto cleanup;
    }

    if (handle->has_timecode) {
        ret = dsdiff_chunk_write_abss(handle->io, &handle->start_timecode);
        if (ret != DSDIFF_SUCCESS) {
            goto cleanup;
        }
    } else {
        handle->timecode_chunk_pos = 0;
    }

    /*
     * The LSCO chunk is always there, so the configuration can still be set
     * while audio is being written behind it.
     */
    if (!handle->has_loudspeaker_config) {
        handle->loudspeaker_config = DSDIFF_LS_CONFIG_INVALID;
        handle->has_loudspeaker_config = 1;
    }

    ret = dsdiff_io_get_position(handle->io, &handle->loudspeaker_chunk_pos);
    if (ret != DSDIFF_SUCCESS) {
        goto cleanup;
    }

    ret = dsdiff_chunk_write_lsco(handle->io, handle->loudspeaker_config);
    if (ret != DSDIFF_SUCCESS) {
        goto cleanup;
    }

    ret = dsdiff_chunk_write_header(handle->io,
                                    handle->is_dst_format ? DST_FOURCC : DSD_FOURCC,
                                    0, &handle->sound_chunk_pos);
    if (ret != DSDIFF_SUCCESS) {
        goto cleanup;
    }

    ret = dsdiff_chunk_patch_size(handle->io, prop_chunk_pos,
                                  handle->sound_chunk_pos - prop_chunk_pos - DSDIFF_CHUNK_HEADER_SIZE);
    if (ret != DSDIFF_SUCCESS) {
        goto cleanup;
    }

    frte_chunk_pos = handle->sound_chunk_pos + DSDIFF_CHUNK_HEADER_SIZE;
    ret = dsdiff_io_set_position(handle->io, frte_chunk_pos);
    if (ret == DSDIFF_SUCCESS && handle->is_dst_format) {
        ret = dsdiff_chunk_write_frte(handle->io, 0, handle->dst_frame_rate);
    }
    if (ret != DSDIFF_SUCCESS) {
        goto cleanup;
    }

    ret = dsdiff_io_get_position(handle->io, &handle->sound_data_start_pos);
    if (ret != DSDIFF_SUCCESS) {
        goto cleanup;
    }

    handle->sound_data_end_pos = handle->sound_data_start_pos;
    handle->sound_data_size = handle->sound_data_start_pos - frte_chunk_pos;

    return DSDIFF_SUCCESS;

cleanup:
    dsdiff_release_handle(handle);
    return ret;
}

/* Shared by dsdiff_open() and dsdiff_modify() */
static int dsdiff_open_existing(dsdiff_t *handle, const char *filename, dsdiff_file_mode_t mode) {
    int ret;

    if (!handle || !filename || filename[0] == '\0') {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    if (handle->mode != DSDIFF_FILE_MODE_CLOSED) {
        return DSDIFF_ERROR_ALREADY_OPEN;
    }

    /* Drop settings meant for dsdiff_create(), the file supplies its own */
    dsdiff_release_handle(handle);

    ret = dsdiff_chunk_file_open(&handle->io, filename, mode);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    handle->mode = mode;

    ret = dsdiff_parse_file(handle);
    if (ret == DSDIFF_SUCCESS) {
        ret = dsdiff_seek_dsd_start(handle);
    }
    if (ret != DSDIFF_SUCCESS) {
        dsdiff_release_handle(handle);
    }

    return ret;
}

int dsdiff_open(dsdiff_t *handle, const char *filename) {
    return dsdiff_open_existing(handle, filename, DSDIFF_FILE_MODE_READ);
}

int dsdiff_modify(dsdiff_t *handle, const char *filename) {
    return dsdiff_open_existing(handle, filename, DSDIFF_FILE_MODE_MODIFY);
}

/* Write everything behind the audio and update the headers */
static int dsdiff_write_file_structure(dsdiff_t *handle) {
    int ret;
    uint64_t end_pos;

    /* The index is about to be overwritten in the file */
    ret = dsdiff_read_index(handle);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    ret = dsdiff_io_set_position(handle->io, handle->sound_data_end_pos);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    if (handle->sound_data_size % 2 != 0) {
        ret = dsdiff_io_write_pad_byte(handle->io);
        if (ret != DSDIFF_SUCCESS) {
            return ret;
        }
    }

    ret = dsdiff_write_metadata(handle);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    ret = dsdiff_io_get_position(handle->io, &end_pos);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    ret = dsdiff_io_truncate(handle->io);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    ret = dsdiff_chunk_patch_size(handle->io, 0, end_pos - DSDIFF_CHUNK_HEADER_SIZE);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    ret = dsdiff_update_headers(handle);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    return dsdiff_io_flush(handle->io);
}

int dsdiff_finalize(dsdiff_t *handle) {
    int ret;
    int position_ret;

    if (!handle) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    if (handle->mode == DSDIFF_FILE_MODE_CLOSED) {
        return DSDIFF_ERROR_NOT_OPEN;
    }

    if (handle->mode == DSDIFF_FILE_MODE_READ) {
        return DSDIFF_ERROR_MODE_READ_ONLY;
    }

    ret = dsdiff_io_check_written(handle->io);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    ret = dsdiff_write_file_structure(handle);

    /* Audio written after this continues where it stopped, also after a failure */
    position_ret = dsdiff_io_set_position(handle->io, handle->sound_data_end_pos);
    return ret != DSDIFF_SUCCESS ? ret : position_ret;
}

int dsdiff_close(dsdiff_t *handle) {
    int ret;

    if (!handle) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    ret = dsdiff_release_handle(handle);
    sa_free(handle);
    return ret;
}

/* =============================================================================
 * File Properties (Read-only)
 * ===========================================================================*/

int dsdiff_get_open_mode(dsdiff_t *handle, dsdiff_file_mode_t *mode) {
    if (!handle || !mode) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    *mode = handle->mode;
    return DSDIFF_SUCCESS;
}

int dsdiff_get_audio_type(dsdiff_t *handle, dsdiff_audio_type_t *audio_type) {
    if (!handle || !audio_type) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    if (handle->mode == DSDIFF_FILE_MODE_CLOSED) {
        return DSDIFF_ERROR_NOT_OPEN;
    }

    *audio_type = handle->is_dst_format ? DSDIFF_AUDIO_DST : DSDIFF_AUDIO_DSD;
    return DSDIFF_SUCCESS;
}

int dsdiff_get_filename(dsdiff_t *handle, char *filename, size_t buffer_size) {
    if (!handle || !filename || buffer_size == 0) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    if (handle->mode == DSDIFF_FILE_MODE_CLOSED) {
        return DSDIFF_ERROR_NOT_OPEN;
    }

    dsdiff_io_get_filename(handle->io, filename, buffer_size);
    return DSDIFF_SUCCESS;
}

int dsdiff_get_channel_count(dsdiff_t *handle, uint16_t *channel_count) {
    if (!handle || !channel_count) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    if (handle->mode == DSDIFF_FILE_MODE_CLOSED) {
        return DSDIFF_ERROR_NOT_OPEN;
    }

    *channel_count = handle->channel_count;
    return DSDIFF_SUCCESS;
}

int dsdiff_get_sample_bits(dsdiff_t *handle, uint16_t *sample_bits) {
    if (!handle || !sample_bits) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    if (handle->mode == DSDIFF_FILE_MODE_CLOSED) {
        return DSDIFF_ERROR_NOT_OPEN;
    }

    *sample_bits = 1;
    return DSDIFF_SUCCESS;
}

int dsdiff_get_sample_rate(dsdiff_t *handle, uint32_t *sample_rate) {
    if (!handle || !sample_rate) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    if (handle->mode == DSDIFF_FILE_MODE_CLOSED) {
        return DSDIFF_ERROR_NOT_OPEN;
    }

    *sample_rate = handle->sample_rate;
    return DSDIFF_SUCCESS;
}

int dsdiff_get_sample_frame_count(dsdiff_t *handle, uint64_t *num_sample_frames) {
    if (!handle || !num_sample_frames) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    if (handle->mode == DSDIFF_FILE_MODE_CLOSED) {
        return DSDIFF_ERROR_NOT_OPEN;
    }

    *num_sample_frames = handle->sample_frame_count;
    return DSDIFF_SUCCESS;
}

int dsdiff_get_dsd_data_size(dsdiff_t *handle, uint64_t *data_size) {
    if (!handle || !data_size) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    if (handle->mode == DSDIFF_FILE_MODE_CLOSED) {
        return DSDIFF_ERROR_NOT_OPEN;
    }

    *data_size = handle->sound_data_size;
    return DSDIFF_SUCCESS;
}

int dsdiff_get_format_version(dsdiff_t *handle,
                               uint8_t *major_version,
                               uint8_t *minor_version) {
    if (!handle || !major_version || !minor_version) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    *major_version = (handle->format_version >> 24) & 0xFF;
    *minor_version = (handle->format_version >> 16) & 0xFF;
    return DSDIFF_SUCCESS;
}

/* =============================================================================
 * Audio Data I/O (DSD Format)
 * ===========================================================================*/

int dsdiff_read_dsd_data(dsdiff_t *handle,
                         uint8_t *buffer,
                         uint32_t byte_count,
                         uint32_t *bytes_read_out) {
    int ret = DSDIFF_SUCCESS;
    uint64_t file_pos;
    size_t transfer_count;
    size_t bytes_read;

    if (!handle || !buffer || !bytes_read_out) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    *bytes_read_out = 0;

    if (handle->mode == DSDIFF_FILE_MODE_CLOSED) {
        return DSDIFF_ERROR_NOT_OPEN;
    }

    if (handle->mode == DSDIFF_FILE_MODE_WRITE) {
        return DSDIFF_ERROR_MODE_WRITE_ONLY;
    }

    if (handle->is_dst_format) {
        return DSDIFF_ERROR_REQUIRES_DSD;
    }

    if (byte_count > 0) {
        transfer_count = byte_count;

        ret = dsdiff_io_get_position(handle->io, &file_pos);
        if (ret != DSDIFF_SUCCESS) {
            return ret;
        }

        if (file_pos < handle->sound_data_end_pos) {
            if ((file_pos + transfer_count) > handle->sound_data_end_pos) {
                transfer_count = (size_t)(handle->sound_data_end_pos - file_pos);
            }

            ret = dsdiff_io_read_bytes(handle->io, buffer, transfer_count, &bytes_read);
            if (ret == DSDIFF_SUCCESS) {
                *bytes_read_out = (uint32_t)bytes_read;
            } else {
                dsdiff_io_set_position(handle->io, file_pos);
            }
        } else {
            ret = DSDIFF_ERROR_END_OF_DATA;
        }
    }

    return ret;
}

int dsdiff_write_dsd_data(dsdiff_t *handle,
                          const uint8_t *buffer,
                          uint32_t byte_count,
                          uint32_t *bytes_written_out) {
    int ret;
    uint64_t file_pos;
    size_t bytes_written;

    if (!handle || !buffer || !bytes_written_out) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    *bytes_written_out = 0;

    if (handle->mode == DSDIFF_FILE_MODE_CLOSED) {
        return DSDIFF_ERROR_NOT_OPEN;
    }

    if (handle->mode != DSDIFF_FILE_MODE_WRITE) {
        return DSDIFF_ERROR_MODE_READ_ONLY;
    }

    if (handle->is_dst_format) {
        return DSDIFF_ERROR_REQUIRES_DSD;
    }

    if (byte_count == 0) {
        return DSDIFF_SUCCESS;
    }

    if (byte_count > DSDIFF_MAX_DATA_SIZE - handle->sound_data_size) {
        return DSDIFF_ERROR_MAX_FILE_SIZE;
    }

    ret = dsdiff_io_check_written(handle->io);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    ret = dsdiff_io_get_position(handle->io, &file_pos);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    ret = dsdiff_io_write_bytes(handle->io, buffer, byte_count, &bytes_written);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    /* After a seek back, only what goes past the old end makes the audio longer */
    if (file_pos + byte_count > handle->sound_data_end_pos) {
        handle->sound_data_end_pos = file_pos + byte_count;
        handle->sound_data_size = handle->sound_data_end_pos - handle->sound_data_start_pos;
        handle->sample_frame_count = handle->sound_data_size / handle->channel_count;
    }
    *bytes_written_out = byte_count;

    return DSDIFF_SUCCESS;
}

int dsdiff_skip_dsd_data(dsdiff_t *handle,
                         uint32_t skip_count,
                         uint32_t *skipped_count) {
    int ret = DSDIFF_SUCCESS;
    uint64_t file_pos;
    uint64_t offset;

    if (!handle || !skipped_count) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    *skipped_count = 0;

    if (handle->mode == DSDIFF_FILE_MODE_CLOSED) {
        return DSDIFF_ERROR_NOT_OPEN;
    }

    if ((handle->mode != DSDIFF_FILE_MODE_READ) && (handle->mode != DSDIFF_FILE_MODE_MODIFY)) {
        return DSDIFF_ERROR_MODE_WRITE_ONLY;
    }

    if (handle->is_dst_format) {
        return DSDIFF_ERROR_REQUIRES_DSD;
    }

    if (skip_count > 0) {
        offset = (uint64_t)skip_count * (uint64_t)handle->channel_count;

        ret = dsdiff_io_get_position(handle->io, &file_pos);
        if (ret != DSDIFF_SUCCESS) {
            return ret;
        }

        if (file_pos < handle->sound_data_end_pos) {
            if ((file_pos + offset) > handle->sound_data_end_pos) {
                offset = handle->sound_data_end_pos - file_pos;
            }

            ret = dsdiff_io_seek(handle->io, offset, DSDIFF_SEEK_CUR, &file_pos);
            if (ret == DSDIFF_SUCCESS) {
                *skipped_count = (uint32_t)(offset / handle->channel_count);
            }
        } else {
            ret = DSDIFF_ERROR_END_OF_DATA;
        }
    }

    return ret;
}

int dsdiff_seek_dsd_data(dsdiff_t *handle,
                          int64_t frame_offset,
                          dsdiff_seek_dir_t origin) {
    int ret;
    uint64_t base;
    uint64_t distance;

    if (!handle) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    if (handle->mode == DSDIFF_FILE_MODE_CLOSED) {
        return DSDIFF_ERROR_NOT_OPEN;
    }

    /* A DST file is positioned by frame */
    if (handle->is_dst_format) {
        return DSDIFF_ERROR_REQUIRES_DSD;
    }

    switch (origin) {
    case DSDIFF_SEEK_SET:
        base = handle->sound_data_start_pos;
        break;
    case DSDIFF_SEEK_CUR:
        ret = dsdiff_io_get_position(handle->io, &base);
        if (ret != DSDIFF_SUCCESS) {
            return ret;
        }
        if (base < handle->sound_data_start_pos) {
            base = handle->sound_data_start_pos;
        } else if (base > handle->sound_data_end_pos) {
            base = handle->sound_data_end_pos;
        }
        break;
    case DSDIFF_SEEK_END:
        base = handle->sound_data_end_pos;
        break;
    default:
        return DSDIFF_ERROR_INVALID_ARG;
    }

    /* Compare in sample frames, where nothing can overflow */
    if (frame_offset >= 0) {
        distance = (uint64_t)frame_offset;
        if (distance > (handle->sound_data_end_pos - base) / handle->channel_count) {
            base = handle->sound_data_end_pos;
        } else {
            base += distance * handle->channel_count;
        }
    } else {
        distance = 0 - (uint64_t)frame_offset;
        if (distance > (base - handle->sound_data_start_pos) / handle->channel_count) {
            base = handle->sound_data_start_pos;
        } else {
            base -= distance * handle->channel_count;
        }
    }

    return dsdiff_io_set_position(handle->io, base);
}

int dsdiff_seek_dsd_start(dsdiff_t *handle) {
    int ret = DSDIFF_SUCCESS;
    uint64_t file_pos;

    if (!handle) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    if (!handle->is_dst_format) {
        return dsdiff_seek_dsd_data(handle, 0, DSDIFF_SEEK_SET);
    }

    if (handle->mode == DSDIFF_FILE_MODE_CLOSED) {
        return DSDIFF_ERROR_NOT_OPEN;
    }

    if ((handle->mode != DSDIFF_FILE_MODE_READ) && (handle->mode != DSDIFF_FILE_MODE_MODIFY)) {
        return DSDIFF_ERROR_MODE_WRITE_ONLY;
    }

    ret = dsdiff_io_seek(handle->io, handle->sound_data_start_pos, DSDIFF_SEEK_SET, &file_pos);

    return ret;
}

/* =============================================================================
 * Audio Data I/O (DST Compressed Format)
 * ===========================================================================*/

int dsdiff_get_dst_frame_count(dsdiff_t *handle, uint32_t *num_frames) {
    if (!handle || !num_frames) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    *num_frames = handle->dst_frame_count;
    return DSDIFF_SUCCESS;
}

int dsdiff_set_dst_frame_rate(dsdiff_t *handle, uint16_t frame_rate) {
    if (!handle || frame_rate == 0) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    if (handle->mode != DSDIFF_FILE_MODE_WRITE && handle->mode != DSDIFF_FILE_MODE_MODIFY) {
        return DSDIFF_ERROR_INVALID_MODE;
    }

    handle->dst_frame_rate = frame_rate;
    return DSDIFF_SUCCESS;
}

int dsdiff_get_dst_frame_rate(dsdiff_t *handle, uint16_t *frame_rate) {
    if (!handle || !frame_rate) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    *frame_rate = handle->dst_frame_rate;
    return DSDIFF_SUCCESS;
}

int dsdiff_get_dst_max_frame_size(dsdiff_t *handle, uint32_t *frame_size) {
    uint64_t size;

    if (!handle || !frame_size) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    size = (uint64_t)handle->channel_count * (handle->sample_rate / handle->dst_frame_rate / 8) + 1;
    if (size > UINT32_MAX) {
        return DSDIFF_ERROR_INVALID_FILE;
    }

    *frame_size = (uint32_t)size;
    return DSDIFF_SUCCESS;
}

int dsdiff_has_dst_crc(dsdiff_t *handle, int *has_crc) {
    if (!handle || !has_crc) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    *has_crc = handle->has_crc;
    return DSDIFF_SUCCESS;
}

int dsdiff_get_dst_crc_size(dsdiff_t *handle, uint32_t *crc_size) {
    if (!handle || !crc_size) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    *crc_size = handle->crc_size;
    return DSDIFF_SUCCESS;
}

/* Size on disk of a chunk with its header and pad byte */
static uint64_t dsdiff_padded_chunk_size(uint32_t size) {
    return DSDIFF_CHUNK_HEADER_SIZE + (uint64_t)size + size % 2;
}

/**
 * @brief Append a DST frame, with its CRC if crc_data is not NULL
 *
 * Nothing is recorded unless both were written completely.
 */
static int dsdiff_append_dst_frame(dsdiff_t *handle,
                                   const uint8_t *dst_data, uint32_t frame_size,
                                   const uint8_t *crc_data, uint32_t crc_size) {
    int ret;
    uint64_t data_pos;
    uint64_t total_size;

    if (handle->mode == DSDIFF_FILE_MODE_CLOSED) {
        return DSDIFF_ERROR_NOT_OPEN;
    }

    if (handle->mode != DSDIFF_FILE_MODE_WRITE) {
        return DSDIFF_ERROR_MODE_READ_ONLY;
    }

    if (!handle->is_dst_format) {
        return DSDIFF_ERROR_REQUIRES_DST;
    }

    if (frame_size == 0) {
        return DSDIFF_SUCCESS;
    }

    total_size = dsdiff_padded_chunk_size(frame_size);
    if (crc_data) {
        total_size += dsdiff_padded_chunk_size(crc_size);
    }

    ret = dsdiff_io_check_written(handle->io);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    if (total_size > DSDIFF_MAX_DATA_SIZE - handle->sound_data_size ||
        handle->dst_frame_count == UINT32_MAX) {
        return DSDIFF_ERROR_MAX_FILE_SIZE;
    }

    if (handle->dst_frame_count == handle->index_capacity) {
        size_t new_capacity = (size_t)handle->index_capacity + 1000;
        dsdiff_index_t *new_indexes = (dsdiff_index_t *)sa_realloc(
            handle->indexes, new_capacity * sizeof(dsdiff_index_t));
        if (!new_indexes) {
            return DSDIFF_ERROR_OUT_OF_MEMORY;
        }
        handle->indexes = new_indexes;
        handle->index_capacity = (uint32_t)new_capacity;
    }

    ret = dsdiff_chunk_write_dstf(handle->io, frame_size, dst_data, &data_pos);
    if (ret == DSDIFF_SUCCESS && crc_data) {
        ret = dsdiff_chunk_write_dstc(handle->io, crc_size, crc_data);
    }
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    handle->indexes[handle->dst_frame_count].offset = data_pos;
    handle->indexes[handle->dst_frame_count].length = frame_size;
    handle->dst_frame_count++;
    handle->sound_data_size += total_size;
    handle->sound_data_end_pos += total_size;

    return DSDIFF_SUCCESS;
}

int dsdiff_write_dst_frame(dsdiff_t *handle,
                           const uint8_t *dst_data,
                           uint32_t frame_size) {
    if (!handle || !dst_data) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    if (handle->has_crc) {
        return DSDIFF_ERROR_CRC_ALREADY_PRESENT;
    }

    return dsdiff_append_dst_frame(handle, dst_data, frame_size, NULL, 0);
}

int dsdiff_write_dst_frame_with_crc(dsdiff_t *handle,
                                    const uint8_t *dst_data,
                                    uint32_t frame_size,
                                    const uint8_t *crc_data,
                                    uint32_t crc_size) {
    int ret;

    if (!handle || !dst_data || !crc_data || crc_size == 0) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    /* Either every frame has a CRC or none has */
    if (handle->dst_frame_count != 0 && !handle->has_crc) {
        return DSDIFF_ERROR_NO_CRC;
    }

    ret = dsdiff_append_dst_frame(handle, dst_data, frame_size, crc_data, crc_size);
    if (ret == DSDIFF_SUCCESS && handle->dst_frame_count != 0) {
        handle->has_crc = 1;
        handle->crc_size = crc_size;
    }

    return ret;
}

/**
 * @brief Read the next DST frame, with its CRC if crc_data is not NULL
 *
 * On an error, the file stays positioned at the frame.
 */
static int dsdiff_read_next_dst_frame(dsdiff_t *handle,
                                      uint8_t *dst_data, uint32_t max_frame_size,
                                      uint32_t *frame_size,
                                      uint8_t *crc_data, uint32_t max_crc_size,
                                      uint32_t *crc_size) {
    int ret;
    uint64_t start_pos;
    dsdiff_chunk_info_t frame;
    dsdiff_chunk_info_t crc;

    if (handle->mode == DSDIFF_FILE_MODE_CLOSED) {
        return DSDIFF_ERROR_NOT_OPEN;
    }

    if (handle->mode == DSDIFF_FILE_MODE_WRITE) {
        return DSDIFF_ERROR_MODE_WRITE_ONLY;
    }

    if (!handle->is_dst_format) {
        return DSDIFF_ERROR_REQUIRES_DST;
    }

    ret = dsdiff_io_get_position(handle->io, &start_pos);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    for (;;) {
        ret = dsdiff_chunk_next(handle->io, handle->sound_data_end_pos, &frame);
        if (ret != DSDIFF_SUCCESS) {
            goto fail;
        }

        if (frame.type == DSDIFF_CHUNK_DSTF) {
            break;
        }

        ret = dsdiff_io_set_position(handle->io, frame.next);
        if (ret != DSDIFF_SUCCESS) {
            goto fail;
        }
    }

    if (frame.size > max_frame_size) {
        ret = DSDIFF_ERROR_BUFFER_TOO_SMALL;
        goto fail;
    }

    ret = dsdiff_io_read_bytes(handle->io, dst_data, (size_t)frame.size, NULL);
    if (ret != DSDIFF_SUCCESS) {
        goto fail;
    }

    if (frame.next != frame.data_end) {
        ret = dsdiff_io_read_pad_byte(handle->io);
        if (ret != DSDIFF_SUCCESS) {
            goto fail;
        }
    }

    if (crc_data && handle->has_crc) {
        ret = dsdiff_chunk_next(handle->io, handle->sound_data_end_pos, &crc);
        if (ret == DSDIFF_SUCCESS && crc.type == DSDIFF_CHUNK_DSTC) {
            if (crc.size > max_crc_size) {
                ret = DSDIFF_ERROR_BUFFER_TOO_SMALL;
                goto fail;
            }

            ret = dsdiff_io_read_bytes(handle->io, crc_data, (size_t)crc.size, NULL);
            if (ret != DSDIFF_SUCCESS) {
                goto fail;
            }
            *crc_size = (uint32_t)crc.size;
        } else if (ret == DSDIFF_ERROR_READ_FAILED) {
            goto fail;
        }

        /* Whatever is wrong with the next chunk shows up when it is read itself */
        ret = dsdiff_io_set_position(handle->io, *crc_size != 0 ? crc.next : frame.next);
        if (ret != DSDIFF_SUCCESS) {
            goto fail;
        }
    }

    *frame_size = (uint32_t)frame.size;
    return DSDIFF_SUCCESS;

fail:
    dsdiff_io_set_position(handle->io, start_pos);
    return ret;
}

int dsdiff_read_dst_frame(dsdiff_t *handle,
                          uint8_t *dst_data,
                          uint32_t max_frame_size,
                          uint32_t *frame_size) {
    if (!handle || !dst_data || !frame_size) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    *frame_size = 0;

    return dsdiff_read_next_dst_frame(handle, dst_data, max_frame_size, frame_size,
                                      NULL, 0, NULL);
}

int dsdiff_read_dst_frame_with_crc(dsdiff_t *handle,
                                   uint8_t *dst_data,
                                   uint32_t max_frame_size,
                                   uint32_t *frame_size,
                                   uint8_t *crc_data,
                                   uint32_t max_crc_size,
                                   uint32_t *crc_size) {
    int ret;

    if (!handle || !dst_data || !frame_size || !crc_data || !crc_size) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    *frame_size = 0;
    *crc_size = 0;

    ret = dsdiff_read_next_dst_frame(handle, dst_data, max_frame_size, frame_size,
                                     crc_data, max_crc_size, crc_size);
    if (ret != DSDIFF_SUCCESS) {
        *crc_size = 0;
    }

    return ret;
}

int dsdiff_has_dst_index(dsdiff_t *handle, int *has_index) {
    if (!handle || !has_index) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    *has_index = handle->has_index;
    return DSDIFF_SUCCESS;
}

int dsdiff_seek_dst_frame(dsdiff_t *handle, uint32_t frame_index) {
    int ret;
    uint64_t saved_pos;
    uint64_t data_pos;
    dsdiff_chunk_info_t frame;

    if (!handle) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    if (!handle->has_index) {
        return DSDIFF_ERROR_NO_DST_INDEX;
    }

    if (frame_index >= handle->dst_frame_count) {
        return DSDIFF_ERROR_END_OF_DATA;
    }

    ret = dsdiff_read_index(handle);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    /* The index stores the position of the frame data, behind the chunk header */
    data_pos = handle->indexes[frame_index].offset;
    if (data_pos < handle->sound_data_start_pos + DSDIFF_CHUNK_HEADER_SIZE ||
        data_pos > handle->sound_data_end_pos) {
        return DSDIFF_ERROR_INVALID_CHUNK;
    }

    ret = dsdiff_io_get_position(handle->io, &saved_pos);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    ret = dsdiff_io_set_position(handle->io, data_pos - DSDIFF_CHUNK_HEADER_SIZE);
    if (ret == DSDIFF_SUCCESS) {
        ret = dsdiff_chunk_next(handle->io, handle->sound_data_end_pos, &frame);
    }
    if (ret == DSDIFF_SUCCESS && frame.type != DSDIFF_CHUNK_DSTF) {
        ret = DSDIFF_ERROR_INVALID_CHUNK;
    }
    if (ret != DSDIFF_SUCCESS) {
        dsdiff_io_set_position(handle->io, saved_pos);
        return ret;
    }

    return dsdiff_io_set_position(handle->io, frame.header_pos);
}

/* Leaves the position for sequential reads where it was */
static int dsdiff_read_dst_frame_at(dsdiff_t *handle, uint32_t frame_index,
                                    uint8_t *dst_data, uint32_t max_frame_size,
                                    uint32_t *frame_size,
                                    uint8_t *crc_data, uint32_t max_crc_size,
                                    uint32_t *crc_size) {
    int ret, restore_ret;
    uint64_t saved_pos;

    if (!handle->has_index) {
        return DSDIFF_ERROR_NO_DST_INDEX;
    }

    ret = dsdiff_io_get_position(handle->io, &saved_pos);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    ret = dsdiff_seek_dst_frame(handle, frame_index);
    if (ret == DSDIFF_SUCCESS) {
        ret = dsdiff_read_next_dst_frame(handle, dst_data, max_frame_size, frame_size,
                                         crc_data, max_crc_size, crc_size);
    }

    restore_ret = dsdiff_io_set_position(handle->io, saved_pos);
    return ret != DSDIFF_SUCCESS ? ret : restore_ret;
}

int dsdiff_read_dst_frame_at_index(dsdiff_t *handle,
                                   uint32_t frame_index,
                                   uint8_t *dst_data,
                                   uint32_t max_frame_size,
                                   uint32_t *frame_size) {
    if (!handle || !dst_data || !frame_size) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    *frame_size = 0;

    return dsdiff_read_dst_frame_at(handle, frame_index, dst_data, max_frame_size,
                                    frame_size, NULL, 0, NULL);
}

int dsdiff_read_dst_frame_at_index_with_crc(dsdiff_t *handle,
                                            uint32_t frame_index,
                                            uint8_t *dst_data,
                                            uint32_t max_frame_size,
                                            uint32_t *frame_size,
                                            uint8_t *crc_data,
                                            uint32_t max_crc_size,
                                            uint32_t *crc_size) {
    int ret;

    if (!handle || !dst_data || !frame_size || !crc_data || !crc_size) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    *frame_size = 0;
    *crc_size = 0;

    ret = dsdiff_read_dst_frame_at(handle, frame_index, dst_data, max_frame_size,
                                   frame_size, crc_data, max_crc_size, crc_size);
    if (ret != DSDIFF_SUCCESS) {
        *crc_size = 0;
    }

    return ret;
}

int dsdiff_get_dst_frame_size(dsdiff_t *handle,
                              uint32_t frame_index,
                              uint32_t *frame_size) {
    int ret;

    if (!handle || !frame_size) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    *frame_size = 0;

    if (!handle->has_index) {
        return DSDIFF_ERROR_NO_DST_INDEX;
    }

    if (frame_index >= handle->dst_frame_count) {
        return DSDIFF_ERROR_END_OF_DATA;
    }

    ret = dsdiff_read_index(handle);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    *frame_size = handle->indexes[frame_index].length;

    return DSDIFF_SUCCESS;
}

/* =============================================================================
 * Channel Configuration
 * ===========================================================================*/

int dsdiff_get_channel_ids(dsdiff_t *handle, dsdiff_channel_id_t *channel_ids) {
    int channel;

    if (!handle || !channel_ids) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    memset(channel_ids, 0, sizeof(*channel_ids));

    if (handle->mode == DSDIFF_FILE_MODE_CLOSED) {
        return DSDIFF_ERROR_NOT_OPEN;
    }

    if (handle->channel_ids == NULL) {
        return DSDIFF_ERROR_NO_CHANNEL_INFO;
    }

    for (channel = 0; channel < handle->channel_count; channel++) {
        channel_ids[channel] = handle->channel_ids[channel];
    }

    return DSDIFF_SUCCESS;
}

int dsdiff_set_channel_ids(dsdiff_t *handle, const dsdiff_channel_id_t *channel_ids, uint16_t channel_count) {
    int channel;

    if (!handle || !channel_ids) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    if (handle->mode == DSDIFF_FILE_MODE_CLOSED) {
        return DSDIFF_ERROR_NOT_OPEN;
    }

    if (handle->mode == DSDIFF_FILE_MODE_READ) {
        return DSDIFF_ERROR_MODE_READ_ONLY;
    }

    /* The CHNL chunk is already in the file and cannot change size */
    if (handle->channel_count != channel_count) {
        return DSDIFF_ERROR_INVALID_CHANNELS;
    }

    for (channel = 0; channel < channel_count; channel++) {
        uint32_t fourcc;
        if (dsdiff_channel_id_to_fourcc(channel_ids[channel], &fourcc) != DSDIFF_SUCCESS) {
            return DSDIFF_ERROR_INVALID_CHANNELS;
        }
    }

    /*
     * Validate channel configuration for standard speaker layouts.
     * For recognized layouts (stereo, 5.0, 5.1), enforce proper channel ordering
     * or reject invalid combinations where all expected channels are present
     * but in wrong order (which would indicate user error rather than custom layout).
     */

    /* Stereo (2.0): must be SLFT, SRGT in that order if both are stereo channels */
    if (channel_count == 2) {
        if (channel_ids[0] == DSDIFF_CHAN_SLFT && channel_ids[1] == DSDIFF_CHAN_SRGT) {
            /* Valid stereo configuration */
        } else if ((channel_ids[0] == DSDIFF_CHAN_SLFT || channel_ids[0] == DSDIFF_CHAN_SRGT) &&
                   (channel_ids[1] == DSDIFF_CHAN_SLFT || channel_ids[1] == DSDIFF_CHAN_SRGT)) {
            /* Both channels are stereo but wrong order (e.g., SRGT, SLFT) */
            return DSDIFF_ERROR_INVALID_CHANNELS;
        }
        /* Other 2-channel configs (e.g., custom) are allowed */
    } else if (channel_count == 5) {
        /* 5.0 surround: MLFT, MRGT, C, LS, RS in that order */
        if (channel_ids[0] == DSDIFF_CHAN_MLFT && channel_ids[1] == DSDIFF_CHAN_MRGT &&
            channel_ids[2] == DSDIFF_CHAN_C && channel_ids[3] == DSDIFF_CHAN_LS &&
            channel_ids[4] == DSDIFF_CHAN_RS) {
            /* Valid 5.0 configuration */
        } else {
            /* Check if all 5.0 channels present but in wrong order */
            int has_mlft = 0, has_mrgt = 0, has_c = 0, has_ls = 0, has_rs = 0;
            for (channel = 0; channel < channel_count; channel++) {
                if (channel_ids[channel] == DSDIFF_CHAN_MLFT) has_mlft = 1;
                else if (channel_ids[channel] == DSDIFF_CHAN_MRGT) has_mrgt = 1;
                else if (channel_ids[channel] == DSDIFF_CHAN_C) has_c = 1;
                else if (channel_ids[channel] == DSDIFF_CHAN_LS) has_ls = 1;
                else if (channel_ids[channel] == DSDIFF_CHAN_RS) has_rs = 1;
            }
            if (has_mlft && has_mrgt && has_c && has_ls && has_rs) {
                /* Has all 5.0 channels but wrong order - reject */
                return DSDIFF_ERROR_INVALID_CHANNELS;
            }
            /* Other 5-channel configs allowed (custom layouts) */
        }
    } else if (channel_count == 6) {
        /* 5.1 surround: MLFT, MRGT, C, LFE, LS, RS in that order */
        if (channel_ids[0] == DSDIFF_CHAN_MLFT && channel_ids[1] == DSDIFF_CHAN_MRGT &&
            channel_ids[2] == DSDIFF_CHAN_C && channel_ids[3] == DSDIFF_CHAN_LFE &&
            channel_ids[4] == DSDIFF_CHAN_LS && channel_ids[5] == DSDIFF_CHAN_RS) {
            /* Valid 5.1 configuration */
        } else {
            /* Check if all 5.1 channels present but in wrong order */
            int has_mlft = 0, has_mrgt = 0, has_c = 0, has_lfe = 0, has_ls = 0, has_rs = 0;
            for (channel = 0; channel < channel_count; channel++) {
                if (channel_ids[channel] == DSDIFF_CHAN_MLFT) has_mlft = 1;
                else if (channel_ids[channel] == DSDIFF_CHAN_MRGT) has_mrgt = 1;
                else if (channel_ids[channel] == DSDIFF_CHAN_C) has_c = 1;
                else if (channel_ids[channel] == DSDIFF_CHAN_LFE) has_lfe = 1;
                else if (channel_ids[channel] == DSDIFF_CHAN_LS) has_ls = 1;
                else if (channel_ids[channel] == DSDIFF_CHAN_RS) has_rs = 1;
            }
            if (has_mlft && has_mrgt && has_c && has_lfe && has_ls && has_rs) {
                /* Has all 5.1 channels but wrong order - reject */
                return DSDIFF_ERROR_INVALID_CHANNELS;
            }
            /* Other 6-channel configs allowed (custom layouts) */
        }
    }

    memcpy(handle->channel_ids, channel_ids, channel_count * sizeof(*channel_ids));
    handle->channel_ids_changed = 1;

    return DSDIFF_SUCCESS;
}

int dsdiff_has_loudspeaker_config(dsdiff_t *handle, int *has_config) {
    if (!handle || !has_config) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    *has_config = handle->has_loudspeaker_config;
    return DSDIFF_SUCCESS;
}

int dsdiff_set_loudspeaker_config(dsdiff_t *handle,
                                  dsdiff_loudspeaker_config_t loudspeaker_config) {
    if (!handle) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    if (handle->mode == DSDIFF_FILE_MODE_READ) {
        return DSDIFF_ERROR_MODE_READ_ONLY;
    }

    if ((handle->mode == DSDIFF_FILE_MODE_MODIFY) &&
        (handle->has_loudspeaker_config == 0)) {
        return DSDIFF_ERROR_NO_LSCONFIG;
    }

    handle->loudspeaker_config = loudspeaker_config;
    handle->has_loudspeaker_config = 1;
    return DSDIFF_SUCCESS;
}

int dsdiff_get_loudspeaker_config(dsdiff_t *handle,
                                  dsdiff_loudspeaker_config_t *loudspeaker_config) {
    if (!handle || !loudspeaker_config) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    if (handle->has_loudspeaker_config == 0) {
        return DSDIFF_ERROR_NO_LSCONFIG;
    }

    *loudspeaker_config = handle->loudspeaker_config;
    return DSDIFF_SUCCESS;
}

/* =============================================================================
 * Timecode
 * ===========================================================================*/

int dsdiff_get_start_timecode(dsdiff_t *handle,
                              dsdiff_timecode_t *start_timecode) {
    if (!handle || !start_timecode) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    memset(start_timecode, 0, sizeof(*start_timecode));

    if (handle->mode == DSDIFF_FILE_MODE_CLOSED) {
        return DSDIFF_ERROR_NOT_OPEN;
    }

    if (!handle->has_timecode) {
        return DSDIFF_ERROR_NO_TIMECODE;
    }

    *start_timecode = handle->start_timecode;
    return DSDIFF_SUCCESS;
}

int dsdiff_set_start_timecode(dsdiff_t *handle,
                              const dsdiff_timecode_t *start_timecode) {
    if (!handle || !start_timecode) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    if ((handle->mode != DSDIFF_FILE_MODE_CLOSED) &&
        (handle->mode != DSDIFF_FILE_MODE_MODIFY)) {
        return DSDIFF_ERROR_POST_CREATE_FORBIDDEN;
    }

    if ((handle->mode == DSDIFF_FILE_MODE_MODIFY) &&
        (!handle->has_timecode)) {
        return DSDIFF_ERROR_NO_TIMECODE;
    }

    handle->start_timecode = *start_timecode;
    handle->has_timecode = 1;
    return DSDIFF_SUCCESS;
}

int dsdiff_has_start_timecode(dsdiff_t *handle, int *has_timecode) {
    if (!handle || !has_timecode) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    *has_timecode = handle->has_timecode;
    return DSDIFF_SUCCESS;
}

/* =============================================================================
 * Comments
 * ===========================================================================*/

int dsdiff_get_comment_count(dsdiff_t *handle, int *comment_count) {
    if (!handle || !comment_count) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    *comment_count = handle->comment_count;
    return DSDIFF_SUCCESS;
}

int dsdiff_get_comment(dsdiff_t *handle,
                       int comment_index,
                       dsdiff_comment_t *comment) {
    if (!handle || !comment) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    if (comment_index < 0 || comment_index >= handle->comment_count) {
        return DSDIFF_ERROR_NO_COMMENT;
    }

    memcpy(comment, &handle->comments[comment_index], sizeof(dsdiff_comment_t));

    return DSDIFF_SUCCESS;
}

int dsdiff_add_comment(dsdiff_t *handle, const dsdiff_comment_t *comment) {
    dsdiff_comment_t *new_comments;
    dsdiff_comment_t added;
    int ret;

    if (!handle || !comment) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    ret = dsdiff_verify_metadata_writable(handle, handle->comment_chunk_pos);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    if (handle->comment_count == UINT16_MAX) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    new_comments = (dsdiff_comment_t *)sa_realloc(
        handle->comments, ((size_t)handle->comment_count + 1) * sizeof(dsdiff_comment_t));
    if (!new_comments) {
        return DSDIFF_ERROR_OUT_OF_MEMORY;
    }
    handle->comments = new_comments;

    added = *comment;
    if (comment->text && comment->text_length > 0) {
        added.text = (char *)sa_malloc((size_t)comment->text_length + 1);
        if (!added.text) {
            return DSDIFF_ERROR_OUT_OF_MEMORY;
        }
        memcpy(added.text, comment->text, comment->text_length);
        added.text[comment->text_length] = '\0';
    } else {
        added.text = NULL;
        added.text_length = 0;
    }

    handle->comments[handle->comment_count++] = added;

    return DSDIFF_SUCCESS;
}

int dsdiff_delete_comment(dsdiff_t *handle, int comment_index) {
    int ret;

    if (!handle) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    ret = dsdiff_verify_metadata_writable(handle, handle->comment_chunk_pos);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    if (comment_index >= handle->comment_count || comment_index < 0) {
        return DSDIFF_SUCCESS;
    }

    sa_free(handle->comments[comment_index].text);
    handle->comment_count--;
    memmove(&handle->comments[comment_index], &handle->comments[comment_index + 1],
            (size_t)(handle->comment_count - comment_index) * sizeof(dsdiff_comment_t));

    return DSDIFF_SUCCESS;
}

/* =============================================================================
 * ID3 Tags
 * ===========================================================================*/

int dsdiff_get_id3_tag(dsdiff_t *handle,
                       uint8_t **tag_data, uint32_t *tag_size) {
    if (!handle || !tag_data || !tag_size) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    *tag_data = handle->id3_tag;
    *tag_size = handle->id3_tag_size;

    return DSDIFF_SUCCESS;
}

int dsdiff_set_id3_tag(dsdiff_t *handle, const uint8_t *tag_data, uint32_t tag_size) {
    int ret;
    uint8_t *copy;

    if (!handle || !tag_data || tag_size == 0) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    ret = dsdiff_verify_metadata_writable(handle, handle->id3_chunk_pos);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    copy = (uint8_t *)sa_malloc(tag_size);
    if (!copy) {
        return DSDIFF_ERROR_OUT_OF_MEMORY;
    }
    memcpy(copy, tag_data, tag_size);

    sa_free(handle->id3_tag);
    handle->id3_tag = copy;
    handle->id3_tag_size = tag_size;

    return DSDIFF_SUCCESS;
}

/* =============================================================================
 * Per-Track ID3 Tags (Edit Master Mode)
 * ===========================================================================*/

int dsdiff_get_track_id3_count(dsdiff_t *handle, uint32_t *count) {
    if (!handle || !count) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    *count = handle->track_id3_count;
    return DSDIFF_SUCCESS;
}

int dsdiff_get_track_id3_tag(dsdiff_t *handle, uint32_t track_index,
                              uint8_t **tag_data, uint32_t *tag_size) {
    if (!handle || !tag_data || !tag_size) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    if (track_index >= handle->track_id3_count) {
        return DSDIFF_ERROR_TRACK_INDEX_INVALID;
    }

    if (handle->track_id3_tags[track_index] == NULL ||
        handle->track_id3_sizes[track_index] == 0) {
        return DSDIFF_ERROR_NO_TRACK_ID3;
    }

    uint32_t size = handle->track_id3_sizes[track_index];
    *tag_data = (uint8_t *)sa_malloc(size);
    if (!*tag_data) {
        return DSDIFF_ERROR_OUT_OF_MEMORY;
    }

    memcpy(*tag_data, handle->track_id3_tags[track_index], size);
    *tag_size = size;

    return DSDIFF_SUCCESS;
}

/**
 * @brief Store a per-track ID3 tag, growing the list as needed
 *
 * Takes ownership of tag_data, also on failure.
 */
static int dsdiff_store_track_id3(dsdiff_t *handle, uint32_t track_index,
                                  uint8_t *tag_data, uint32_t tag_size) {
    if (track_index >= handle->track_id3_count) {
        size_t new_count = (size_t)track_index + 1;
        uint8_t **new_tags;
        uint32_t *new_sizes;

        new_tags = (uint8_t **)sa_realloc_array(handle->track_id3_tags, new_count, sizeof(*new_tags));
        if (!new_tags) {
            sa_free(tag_data);
            return DSDIFF_ERROR_OUT_OF_MEMORY;
        }
        handle->track_id3_tags = new_tags;

        new_sizes = (uint32_t *)sa_realloc_array(handle->track_id3_sizes, new_count, sizeof(*new_sizes));
        if (!new_sizes) {
            sa_free(tag_data);
            return DSDIFF_ERROR_OUT_OF_MEMORY;
        }
        handle->track_id3_sizes = new_sizes;

        for (size_t i = handle->track_id3_count; i < new_count; i++) {
            new_tags[i] = NULL;
            new_sizes[i] = 0;
        }
        handle->track_id3_count = (uint32_t)new_count;
    }

    sa_free(handle->track_id3_tags[track_index]);
    handle->track_id3_tags[track_index] = tag_data;
    handle->track_id3_sizes[track_index] = tag_size;
    return DSDIFF_SUCCESS;
}

int dsdiff_set_track_id3_tag(dsdiff_t *handle, uint32_t track_index,
                              const uint8_t *tag_data, uint32_t tag_size) {
    int ret;
    uint8_t *copy;

    if (!handle || !tag_data || tag_size == 0) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    ret = dsdiff_verify_metadata_writable(handle, 0);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    if (track_index == UINT32_MAX) {
        return DSDIFF_ERROR_TRACK_INDEX_INVALID;
    }

    if (track_index < handle->locked_track_id3_count) {
        return DSDIFF_ERROR_CHUNK_LOCKED;
    }

    copy = (uint8_t *)sa_malloc(tag_size);
    if (!copy) {
        return DSDIFF_ERROR_OUT_OF_MEMORY;
    }
    memcpy(copy, tag_data, tag_size);

    return dsdiff_store_track_id3(handle, track_index, copy, tag_size);
}

int dsdiff_clear_track_id3_tag(dsdiff_t *handle, uint32_t track_index) {
    int ret;

    if (!handle) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    ret = dsdiff_verify_metadata_writable(handle, 0);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    if (track_index >= handle->track_id3_count) {
        return DSDIFF_ERROR_TRACK_INDEX_INVALID;
    }

    if (track_index < handle->locked_track_id3_count) {
        return DSDIFF_ERROR_CHUNK_LOCKED;
    }

    sa_free(handle->track_id3_tags[track_index]);
    handle->track_id3_tags[track_index] = NULL;
    handle->track_id3_sizes[track_index] = 0;

    return DSDIFF_SUCCESS;
}

/* =============================================================================
 * Manufacturer Specific Data
 * ===========================================================================*/

int dsdiff_has_manufacturer(dsdiff_t *handle, int *has_manufacturer)
{
    if (!handle || !has_manufacturer) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    *has_manufacturer = handle->has_manufacturer;
    return DSDIFF_SUCCESS;
}

int dsdiff_get_manufacturer(dsdiff_t *handle, dsdiff_manufacturer_t *manufacturer)
{
    if (!handle || !manufacturer) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    if (!handle->has_manufacturer) {
        return DSDIFF_ERROR_NO_MANUFACTURER;
    }

    memcpy(manufacturer->man_id, handle->manufacturer_id, 4);
    manufacturer->data_size = handle->manufacturer_data_size;
    manufacturer->data = handle->manufacturer_data;

    return DSDIFF_SUCCESS;
}

int dsdiff_set_manufacturer(dsdiff_t *handle, const dsdiff_manufacturer_t *manufacturer)
{
    int ret;
    uint8_t *new_data = NULL;

    if (!handle || !manufacturer) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    ret = dsdiff_verify_metadata_writable(handle, handle->manufacturer_chunk_pos);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    /* Allocate and copy new data */
    if (manufacturer->data_size > 0 && manufacturer->data != NULL) {
        new_data = (uint8_t *)sa_malloc(manufacturer->data_size);
        if (!new_data) {
            return DSDIFF_ERROR_OUT_OF_MEMORY;
        }
        memcpy(new_data, manufacturer->data, manufacturer->data_size);
    }

    /* Free old data */
    sa_free(handle->manufacturer_data);

    /* Set new values */
    memcpy(handle->manufacturer_id, manufacturer->man_id, 4);
    handle->manufacturer_data = new_data;
    handle->manufacturer_data_size = new_data ? manufacturer->data_size : 0;
    handle->has_manufacturer = 1;

    return DSDIFF_SUCCESS;
}

/* =============================================================================
 * DSD Markers
 * ===========================================================================*/

int dsdiff_get_dsd_marker_count(dsdiff_t *handle, int *marker_count) {
    if (!handle || !marker_count) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    *marker_count = (int)dsdiff_marker_list_get_count(&handle->markers);
    return DSDIFF_SUCCESS;
}

int dsdiff_get_dsd_marker(dsdiff_t *handle,
                          int marker_index,
                          dsdiff_marker_t *marker) {
    if (!handle || !marker) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    if (marker_index < 0 ||
        (uint32_t)marker_index >= dsdiff_marker_list_get_count(&handle->markers)) {
        return DSDIFF_ERROR_NO_MARKER;
    }

    return dsdiff_marker_list_get(&handle->markers, (uint32_t)marker_index, marker, NULL);
}

int dsdiff_add_dsd_marker(dsdiff_t *handle, const dsdiff_marker_t *marker) {
    int ret;

    if (!handle || !marker) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    ret = dsdiff_verify_metadata_writable(handle, handle->diin_chunk_pos);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    return dsdiff_marker_list_add(&handle->markers, marker, handle->sample_rate);
}

int dsdiff_delete_dsd_marker(dsdiff_t *handle, int marker_index) {
    int ret;

    if (!handle) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    ret = dsdiff_verify_metadata_writable(handle, handle->diin_chunk_pos);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    if (marker_index < 0 ||
        (uint32_t)marker_index >= dsdiff_marker_list_get_count(&handle->markers)) {
        return DSDIFF_SUCCESS;
    }

    return dsdiff_marker_list_remove(&handle->markers, (uint32_t)marker_index);
}

int dsdiff_sort_dsd_markers(dsdiff_t *handle, int sort_type) {
    (void)sort_type;

    if (!handle) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    if (!dsdiff_is_chunk_writable(handle, handle->diin_chunk_pos)) {
        return DSDIFF_ERROR_CHUNK_LOCKED;
    }

    dsdiff_marker_list_sort(&handle->markers);

    return DSDIFF_SUCCESS;
}

/* =============================================================================
 * Detailed Information (DIIN Hierarchy)
 * ===========================================================================*/

/* Length with terminator, or 0 if there is no text */
static int dsdiff_text_buffer_size(const char *text) {
    return text ? (int)(strlen(text) + 1) : 0;
}

/**
 * @brief Copy text to a caller's buffer, cutting it off if the buffer is too small
 *
 * @param text Text to copy, may be NULL
 * @param length Buffer size on input, bytes used including terminator on output
 * @param buffer Receives the text, always terminated
 * @param missing_error Error to return if text is NULL
 */
static int dsdiff_get_text(const char *text, uint32_t *length, char *buffer, int missing_error) {
    size_t text_length;

    if (!length || !buffer) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    if (!text) {
        return missing_error;
    }

    if (*length == 0) {
        return DSDIFF_ERROR_BUFFER_TOO_SMALL;
    }

    text_length = strlen(text);
    if (text_length >= *length) {
        text_length = *length - 1;
    }

    memcpy(buffer, text, text_length);
    buffer[text_length] = '\0';
    *length = (uint32_t)text_length + 1;

    return DSDIFF_SUCCESS;
}

/* Replace a text of the DIIN chunk */
static int dsdiff_set_diin_text(dsdiff_t *handle, char **field, const char *text) {
    int ret;
    char *copy;

    ret = dsdiff_verify_metadata_writable(handle, handle->diin_chunk_pos);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    copy = sa_strdup(text);
    if (!copy) {
        return DSDIFF_ERROR_OUT_OF_MEMORY;
    }

    sa_free(*field);
    *field = copy;

    return DSDIFF_SUCCESS;
}

int dsdiff_has_emid(dsdiff_t *handle, int *has_emid) {
    if (!handle || !has_emid) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    *has_emid = dsdiff_text_buffer_size(handle->emid);
    return DSDIFF_SUCCESS;
}

int dsdiff_get_emid(dsdiff_t *handle,
                    uint32_t *length,
                    char *emid) {
    if (!handle) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    return dsdiff_get_text(handle->emid, length, emid, DSDIFF_ERROR_NO_EMID);
}

int dsdiff_set_emid(dsdiff_t *handle, const char *emid) {
    if (!handle || !emid) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    return dsdiff_set_diin_text(handle, &handle->emid, emid);
}

int dsdiff_has_disc_artist(dsdiff_t *handle, int *has_artist) {
    if (!handle || !has_artist) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    *has_artist = dsdiff_text_buffer_size(handle->disc_artist);
    return DSDIFF_SUCCESS;
}

int dsdiff_get_disc_artist(dsdiff_t *handle,
                           uint32_t *length,
                           char *disc_artist) {
    if (!handle) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    return dsdiff_get_text(handle->disc_artist, length, disc_artist, DSDIFF_ERROR_NO_ARTIST);
}

int dsdiff_set_disc_artist(dsdiff_t *handle, const char *disc_artist) {
    if (!handle || !disc_artist) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    return dsdiff_set_diin_text(handle, &handle->disc_artist, disc_artist);
}

int dsdiff_has_disc_title(dsdiff_t *handle, int *has_title) {
    if (!handle || !has_title) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    *has_title = dsdiff_text_buffer_size(handle->disc_title);
    return DSDIFF_SUCCESS;
}

int dsdiff_get_disc_title(dsdiff_t *handle,
                          uint32_t *length,
                          char *disc_title) {
    if (!handle) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    return dsdiff_get_text(handle->disc_title, length, disc_title, DSDIFF_ERROR_NO_TITLE);
}

int dsdiff_set_disc_title(dsdiff_t *handle, const char *disc_title) {
    if (!handle || !disc_title) {
        return DSDIFF_ERROR_INVALID_ARG;
    }

    return dsdiff_set_diin_text(handle, &handle->disc_title, disc_title);
}

/* =============================================================================
 * Internal: Handle Initialization
 * ===========================================================================*/

static void dsdiff_init_handle(dsdiff_t *handle) {
    memset(handle, 0, sizeof(*handle));

    handle->mode = DSDIFF_FILE_MODE_CLOSED;
    handle->format_version = DSDIFF_FILE_VERSION_15;
    handle->dst_frame_rate = 75;
    dsdiff_marker_list_init(&handle->markers);
}

/**
 * @brief Close the file and free everything the handle owns, except the handle itself
 *
 * The handle is afterwards in the same state as after dsdiff_new().
 *
 * @return 0 on success, negative error code if buffered data could not be written
 */
static int dsdiff_release_handle(dsdiff_t *handle) {
    int ret = DSDIFF_SUCCESS;

    if (handle->io) {
        ret = dsdiff_chunk_file_close(handle->io);
    }

    sa_free(handle->channel_ids);
    sa_free(handle->indexes);
    dsdiff_comments_free(handle->comments, handle->comment_count);
    sa_free(handle->id3_tag);
    for (uint32_t i = 0; i < handle->track_id3_count; i++) {
        sa_free(handle->track_id3_tags[i]);
    }
    sa_free(handle->track_id3_tags);
    sa_free(handle->track_id3_sizes);
    sa_free(handle->manufacturer_data);
    sa_free(handle->disc_artist);
    sa_free(handle->disc_title);
    sa_free(handle->emid);
    dsdiff_marker_list_free(&handle->markers);

    dsdiff_init_handle(handle);
    return ret;
}

/* =============================================================================
 * Internal: Validation Helpers
 * ===========================================================================*/

/* Metadata in front of the sound data cannot grow, so only what follows it is rewritten */
static int dsdiff_is_chunk_writable(const dsdiff_t *handle, uint64_t position) {
    return handle->mode != DSDIFF_FILE_MODE_MODIFY || position == 0 ||
           position >= handle->sound_data_end_pos;
}

/**
 * @brief Check that metadata stored at a position can be changed
 *
 * @param position Position of the chunk, 0 if it is not in the file yet
 */
static int dsdiff_verify_metadata_writable(const dsdiff_t *handle, uint64_t position) {
    if (handle->mode != DSDIFF_FILE_MODE_WRITE && handle->mode != DSDIFF_FILE_MODE_MODIFY) {
        return DSDIFF_ERROR_MODE_READ_ONLY;
    }

    return dsdiff_is_chunk_writable(handle, position) ? DSDIFF_SUCCESS : DSDIFF_ERROR_CHUNK_LOCKED;
}

/**
 * @brief Load the DSTI chunk on first use
 *
 * Does nothing for a file without an index. Keeps the file position.
 */
static int dsdiff_read_index(dsdiff_t *handle) {
    int ret, restore_ret;
    uint64_t saved_pos;
    dsdiff_index_t *indexes;

    if (!handle->has_index || handle->dst_frame_count == 0 || handle->indexes) {
        return DSDIFF_SUCCESS;
    }

    if (handle->index_chunk.size / DSDIFF_INDEX_ENTRY_SIZE < handle->dst_frame_count) {
        return DSDIFF_ERROR_INVALID_CHUNK;
    }

    ret = dsdiff_io_get_position(handle->io, &saved_pos);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    indexes = (dsdiff_index_t *)sa_calloc(handle->dst_frame_count, sizeof(dsdiff_index_t));
    if (!indexes) {
        return DSDIFF_ERROR_OUT_OF_MEMORY;
    }

    ret = dsdiff_io_set_position(handle->io, handle->index_chunk.data_start);
    if (ret == DSDIFF_SUCCESS) {
        ret = dsdiff_chunk_read_dsti_contents(handle->io, handle->dst_frame_count, indexes);
    }

    restore_ret = dsdiff_io_set_position(handle->io, saved_pos);
    if (ret == DSDIFF_SUCCESS) {
        ret = restore_ret;
    }
    if (ret != DSDIFF_SUCCESS) {
        sa_free(indexes);
        return ret;
    }

    handle->indexes = indexes;
    return DSDIFF_SUCCESS;
}

/* =============================================================================
 * Internal: File Parsing
 * ===========================================================================*/

static int dsdiff_parse_file(dsdiff_t *handle) {
    int ret;
    dsdiff_chunk_info_t form;
    uint32_t form_type;
    uint64_t file_size;
    uint64_t end;

    ret = dsdiff_chunk_read_header(handle->io, &form);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    if (form.type != DSDIFF_CHUNK_FRM8) {
        return DSDIFF_ERROR_INVALID_FILE;
    }

    ret = dsdiff_io_get_file_size(handle->io, &file_size);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    if (form.size > file_size) {
        return DSDIFF_ERROR_INVALID_FILE;
    }

    end = form.data_start + form.size;
    if (end > file_size) {
        end = file_size;
    }

    ret = dsdiff_io_read_chunk_id(handle->io, &form_type);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    if (form_type != DSD_FOURCC && form_type != DST_FOURCC) {
        return DSDIFF_ERROR_INVALID_FILE;
    }

    return dsdiff_parse_frm8(handle, end);
}

/* =============================================================================
 * Internal: File Writing / Finalization
 * ===========================================================================*/

/**
 * @brief Write everything that follows the sound data, at the current position
 *
 * Chunks stored in front of the sound data stay there and are not repeated.
 */
static int dsdiff_write_metadata(dsdiff_t *handle) {
    int ret;
    uint32_t track_id3_end = handle->track_id3_count;

    if (dsdiff_is_chunk_writable(handle, handle->diin_chunk_pos)) {
        ret = dsdiff_write_diin(handle);
        if (ret != DSDIFF_SUCCESS) {
            return ret;
        }
    }

    if (handle->is_dst_format && handle->indexes &&
        dsdiff_is_chunk_writable(handle, handle->index_chunk.header_pos)) {
        ret = dsdiff_chunk_write_dsti_contents(handle->io, handle->dst_frame_count, handle->indexes);
        if (ret != DSDIFF_SUCCESS) {
            return ret;
        }
    }

    if (handle->comment_count != 0 &&
        dsdiff_is_chunk_writable(handle, handle->comment_chunk_pos)) {
        ret = dsdiff_chunk_write_comt(handle->io, handle->comment_count, handle->comments);
        if (ret != DSDIFF_SUCCESS) {
            return ret;
        }
    }

    /*
     * Only their order tells what the tags belong to: the first one to the file, the others to the
     * tracks. An empty chunk takes the place of a tag that is missing in front of another one.
     */
    while (track_id3_end > handle->locked_track_id3_count &&
           handle->track_id3_sizes[track_id3_end - 1] == 0) {
        track_id3_end--;
    }

    if ((handle->id3_tag_size != 0 || track_id3_end > handle->locked_track_id3_count) &&
        dsdiff_is_chunk_writable(handle, handle->id3_chunk_pos)) {
        ret = dsdiff_chunk_write_id3(handle->io, handle->id3_tag, handle->id3_tag_size);
        if (ret != DSDIFF_SUCCESS) {
            return ret;
        }
    }

    for (uint32_t i = handle->locked_track_id3_count; i < track_id3_end; i++) {
        ret = dsdiff_chunk_write_id3(handle->io, handle->track_id3_tags[i],
                                     handle->track_id3_sizes[i]);
        if (ret != DSDIFF_SUCCESS) {
            return ret;
        }
    }

    if (handle->has_manufacturer &&
        dsdiff_is_chunk_writable(handle, handle->manufacturer_chunk_pos)) {
        ret = dsdiff_chunk_write_manf(handle->io, handle->manufacturer_id,
                                      handle->manufacturer_data,
                                      handle->manufacturer_data_size);
        if (ret != DSDIFF_SUCCESS) {
            return ret;
        }
    }

    return DSDIFF_SUCCESS;
}

/**
 * @brief Overwrite the values in front of the sound data that can change after opening
 */
static int dsdiff_update_headers(dsdiff_t *handle) {
    int ret;

    if (handle->channel_ids_changed) {
        ret = dsdiff_io_set_position(handle->io, handle->channel_chunk_pos);
        if (ret == DSDIFF_SUCCESS) {
            ret = dsdiff_chunk_write_chnl(handle->io, handle->channel_count, handle->channel_ids);
        }
        if (ret != DSDIFF_SUCCESS) {
            return ret;
        }
    }

    if (handle->has_timecode) {
        dsdiff_timecode_normalize(&handle->start_timecode, handle->sample_rate);
        ret = dsdiff_io_set_position(handle->io, handle->timecode_chunk_pos);
        if (ret == DSDIFF_SUCCESS) {
            ret = dsdiff_chunk_write_abss(handle->io, &handle->start_timecode);
        }
        if (ret != DSDIFF_SUCCESS) {
            return ret;
        }
    }

    if (handle->has_loudspeaker_config) {
        ret = dsdiff_io_set_position(handle->io, handle->loudspeaker_chunk_pos);
        if (ret == DSDIFF_SUCCESS) {
            ret = dsdiff_chunk_write_lsco(handle->io, handle->loudspeaker_config);
        }
        if (ret != DSDIFF_SUCCESS) {
            return ret;
        }
    }

    ret = dsdiff_chunk_patch_size(handle->io, handle->sound_chunk_pos, handle->sound_data_size);
    if (ret == DSDIFF_SUCCESS && handle->is_dst_format) {
        ret = dsdiff_chunk_write_frte(handle->io, handle->dst_frame_count, handle->dst_frame_rate);
    }

    return ret;
}

static int dsdiff_write_diin(dsdiff_t *handle) {
    int ret;
    uint64_t chunk_pos;
    uint64_t end_pos;
    uint32_t marker_count = dsdiff_marker_list_get_count(&handle->markers);

    if (!handle->emid && !handle->disc_artist && !handle->disc_title && marker_count == 0) {
        return DSDIFF_SUCCESS;
    }

    ret = dsdiff_chunk_write_header(handle->io, DIIN_FOURCC, 0, &chunk_pos);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    if (handle->emid) {
        ret = dsdiff_chunk_write_emid(handle->io, strlen(handle->emid), handle->emid);
        if (ret != DSDIFF_SUCCESS) {
            return ret;
        }
    }

    for (uint32_t i = 0; i < marker_count; i++) {
        dsdiff_marker_t marker;

        ret = dsdiff_marker_list_get(&handle->markers, i, &marker, NULL);
        if (ret != DSDIFF_SUCCESS) {
            return ret;
        }

        ret = dsdiff_chunk_write_mark(handle->io, &marker);
        sa_free(marker.marker_text);
        if (ret != DSDIFF_SUCCESS) {
            return ret;
        }
    }

    if (handle->disc_artist) {
        ret = dsdiff_chunk_write_diar(handle->io, strlen(handle->disc_artist), handle->disc_artist);
        if (ret != DSDIFF_SUCCESS) {
            return ret;
        }
    }

    if (handle->disc_title) {
        ret = dsdiff_chunk_write_diti(handle->io, strlen(handle->disc_title), handle->disc_title);
        if (ret != DSDIFF_SUCCESS) {
            return ret;
        }
    }

    ret = dsdiff_io_get_position(handle->io, &end_pos);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    ret = dsdiff_chunk_patch_size(handle->io, chunk_pos,
                                  end_pos - chunk_pos - DSDIFF_CHUNK_HEADER_SIZE);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    return dsdiff_io_set_position(handle->io, end_pos);
}

#define CHUNK_BIT(name) (UINT32_C(1) << DSDIFF_CHUNK_##name)

/**
 * @brief Record a chunk that a container may hold only once
 *
 * @param seen Bits of the chunks found so far
 * @param once Bits of the chunks that may not be repeated
 * @return 0 on success, DSDIFF_ERROR_INVALID_FILE if the chunk was already there
 */
static int dsdiff_mark_seen(uint32_t *seen, uint32_t once, dsdiff_chunk_type_t type) {
    uint32_t bit;

    if (type >= DSDIFF_CHUNK_MAX) {
        return DSDIFF_SUCCESS;
    }

    bit = UINT32_C(1) << type;
    if (*seen & once & bit) {
        return DSDIFF_ERROR_INVALID_FILE;
    }

    *seen |= bit;
    return DSDIFF_SUCCESS;
}

static int dsdiff_parse_frm8(dsdiff_t *handle, uint64_t end) {
    static const uint32_t once = CHUNK_BIT(FVER) | CHUNK_BIT(PROP) | CHUNK_BIT(DSD) |
                                 CHUNK_BIT(DST) | CHUNK_BIT(DSTI) | CHUNK_BIT(DIIN) |
                                 CHUNK_BIT(COMT);
    int ret;
    dsdiff_chunk_info_t info;
    uint32_t seen = 0;
    uint32_t required;
    uint32_t forbidden;
    uint32_t track_id3_count = 0;
    uint8_t *data;
    uint32_t data_size;

    while ((ret = dsdiff_chunk_next(handle->io, end, &info)) == DSDIFF_SUCCESS) {
        ret = dsdiff_mark_seen(&seen, once, info.type);
        if (ret != DSDIFF_SUCCESS) {
            return ret;
        }

        switch (info.type) {
            case DSDIFF_CHUNK_FRM8:
                return DSDIFF_ERROR_INVALID_FILE;

            case DSDIFF_CHUNK_FVER:
                ret = dsdiff_chunk_read_fver(handle->io, info.size, &handle->format_version);
                if (ret == DSDIFF_SUCCESS && handle->format_version >> 24 != 1) {
                    ret = DSDIFF_ERROR_INVALID_VERSION;
                }
                break;

            case DSDIFF_CHUNK_PROP:
                ret = dsdiff_parse_prop(handle, &info);
                break;

            case DSDIFF_CHUNK_DSD:
                handle->sound_data_start_pos = info.data_start;
                break;

            case DSDIFF_CHUNK_DST:
                ret = dsdiff_parse_dst(handle, &info);
                break;

            case DSDIFF_CHUNK_DSTI:
                handle->index_chunk = info;
                handle->has_index = 1;
                break;

            case DSDIFF_CHUNK_DIIN:
                handle->diin_chunk_pos = info.header_pos;
                ret = dsdiff_parse_diin(handle, &info);
                break;

            case DSDIFF_CHUNK_COMT:
                handle->comment_chunk_pos = info.header_pos;
                ret = dsdiff_chunk_read_comt(handle->io, info.size,
                                             &handle->comment_count, &handle->comments);
                break;

            case DSDIFF_CHUNK_ID3:
                /* The first tag is about the whole file, the others are one per track */
                ret = dsdiff_chunk_read_blob(handle->io, info.size, &data, &data_size);
                if (ret != DSDIFF_SUCCESS) {
                    return ret;
                }
                if (handle->id3_chunk_pos == 0) {
                    handle->id3_chunk_pos = info.header_pos;
                    handle->id3_tag = data;
                    handle->id3_tag_size = data_size;
                } else {
                    ret = dsdiff_store_track_id3(handle, track_id3_count++, data, data_size);
                    if (!(seen & (CHUNK_BIT(DSD) | CHUNK_BIT(DST)))) {
                        handle->locked_track_id3_count = track_id3_count;
                    }
                }
                break;

            case DSDIFF_CHUNK_MANF:
                handle->manufacturer_chunk_pos = info.header_pos;
                sa_free(handle->manufacturer_data);
                handle->manufacturer_data = NULL;
                ret = dsdiff_chunk_read_manf(handle->io, info.size, handle->manufacturer_id,
                                             &handle->manufacturer_data,
                                             &handle->manufacturer_data_size);
                handle->has_manufacturer = 1;
                break;

            default:
                break;
        }

        if (ret != DSDIFF_SUCCESS) {
            return ret;
        }

        if (info.type == DSDIFF_CHUNK_DSD || info.type == DSDIFF_CHUNK_DST) {
            handle->sound_chunk_pos = info.header_pos;
            handle->sound_data_size = info.size;
            handle->sound_data_end_pos = info.data_end;
        }

        ret = dsdiff_io_set_position(handle->io, info.next);
        if (ret != DSDIFF_SUCCESS) {
            return ret;
        }
    }

    if (ret != DSDIFF_ERROR_END_OF_DATA) {
        return ret;
    }

    /* PROP says which kind of sound data chunk belongs in the file */
    required = CHUNK_BIT(FVER) | CHUNK_BIT(PROP);
    if (handle->is_dst_format) {
        required |= CHUNK_BIT(DST);
        forbidden = CHUNK_BIT(DSD);
    } else {
        required |= CHUNK_BIT(DSD);
        forbidden = CHUNK_BIT(DST) | CHUNK_BIT(DSTI);
    }
    if ((seen & required) != required || (seen & forbidden) != 0) {
        return DSDIFF_ERROR_INVALID_FILE;
    }

    if (!handle->is_dst_format) {
        handle->sample_frame_count = handle->sound_data_size / handle->channel_count;
    }

    return DSDIFF_SUCCESS;
}

static int dsdiff_parse_prop(dsdiff_t *handle, const dsdiff_chunk_info_t *prop) {
    static const uint32_t required = CHUNK_BIT(FS) | CHUNK_BIT(CHNL) | CHUNK_BIT(CMPR);
    static const uint32_t once = CHUNK_BIT(FS) | CHUNK_BIT(CHNL) | CHUNK_BIT(CMPR) |
                                 CHUNK_BIT(ABSS) | CHUNK_BIT(LSCO);
    int ret;
    dsdiff_chunk_info_t info;
    dsdiff_audio_type_t compression_type;
    uint32_t seen = 0;

    ret = dsdiff_chunk_read_prop_type(handle->io, prop->size);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    while ((ret = dsdiff_chunk_next(handle->io, prop->data_end, &info)) == DSDIFF_SUCCESS) {
        ret = dsdiff_mark_seen(&seen, once, info.type);
        if (ret != DSDIFF_SUCCESS) {
            return ret;
        }

        switch (info.type) {
            case DSDIFF_CHUNK_FS:
                ret = dsdiff_chunk_read_fs(handle->io, info.size, &handle->sample_rate);
                if (ret == DSDIFF_SUCCESS && handle->sample_rate < DSDIFF_SAMPLE_FREQ_1FS) {
                    ret = DSDIFF_ERROR_INVALID_FILE;
                }
                break;

            case DSDIFF_CHUNK_CHNL:
                handle->channel_chunk_pos = info.header_pos;
                ret = dsdiff_chunk_read_chnl(handle->io, info.size,
                                             &handle->channel_count, &handle->channel_ids);
                break;

            case DSDIFF_CHUNK_CMPR:
                ret = dsdiff_chunk_read_cmpr(handle->io, info.size, &compression_type);
                if (ret == DSDIFF_SUCCESS) {
                    handle->is_dst_format = (compression_type == DSDIFF_AUDIO_DST);
                }
                break;

            case DSDIFF_CHUNK_ABSS:
                handle->timecode_chunk_pos = info.header_pos;
                handle->has_timecode = 1;
                ret = dsdiff_chunk_read_abss(handle->io, info.size, &handle->start_timecode);
                break;

            case DSDIFF_CHUNK_LSCO:
                handle->loudspeaker_chunk_pos = info.header_pos;
                handle->has_loudspeaker_config = 1;
                ret = dsdiff_chunk_read_lsco(handle->io, info.size, &handle->loudspeaker_config);
                break;

            default:
                break;
        }

        if (ret == DSDIFF_SUCCESS) {
            ret = dsdiff_io_set_position(handle->io, info.next);
        }
        if (ret != DSDIFF_SUCCESS) {
            return ret;
        }
    }

    if (ret != DSDIFF_ERROR_END_OF_DATA) {
        return ret;
    }

    return (seen & required) == required ? DSDIFF_SUCCESS : DSDIFF_ERROR_INVALID_FILE;
}

static int dsdiff_parse_dst(dsdiff_t *handle, const dsdiff_chunk_info_t *dst) {
    int ret;
    dsdiff_chunk_info_t info;

    ret = dsdiff_chunk_next(handle->io, dst->data_end, &info);
    if (ret == DSDIFF_ERROR_END_OF_DATA ||
        (ret == DSDIFF_SUCCESS && info.type != DSDIFF_CHUNK_FRTE)) {
        return DSDIFF_ERROR_INVALID_FILE;
    }
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    ret = dsdiff_chunk_read_frte(handle->io, info.size,
                                 &handle->dst_frame_count, &handle->dst_frame_rate);
    if (ret != DSDIFF_SUCCESS) {
        return ret;
    }

    if (handle->dst_frame_rate == 0) {
        return DSDIFF_ERROR_INVALID_FILE;
    }

    handle->sound_data_start_pos = info.next;

    /* Damage to the first frame is reported when it is read */
    if (dsdiff_io_set_position(handle->io, info.next) == DSDIFF_SUCCESS &&
        dsdiff_chunk_next(handle->io, dst->data_end, &info) == DSDIFF_SUCCESS &&
        info.type == DSDIFF_CHUNK_DSTF &&
        dsdiff_io_set_position(handle->io, info.next) == DSDIFF_SUCCESS &&
        dsdiff_chunk_next(handle->io, dst->data_end, &info) == DSDIFF_SUCCESS &&
        info.type == DSDIFF_CHUNK_DSTC && info.size <= UINT32_MAX) {
        handle->has_crc = 1;
        handle->crc_size = (uint32_t)info.size;
    }

    return DSDIFF_SUCCESS;
}

static int dsdiff_parse_diin(dsdiff_t *handle, const dsdiff_chunk_info_t *diin) {
    int ret;
    dsdiff_chunk_info_t info;
    dsdiff_marker_t marker;

    while ((ret = dsdiff_chunk_next(handle->io, diin->data_end, &info)) == DSDIFF_SUCCESS) {
        switch (info.type) {
            case DSDIFF_CHUNK_EMID:
                sa_free(handle->emid);
                ret = dsdiff_chunk_read_emid(handle->io, info.size, &handle->emid);
                break;

            case DSDIFF_CHUNK_DIAR:
                sa_free(handle->disc_artist);
                ret = dsdiff_chunk_read_diar(handle->io, info.size, &handle->disc_artist);
                break;

            case DSDIFF_CHUNK_DITI:
                sa_free(handle->disc_title);
                ret = dsdiff_chunk_read_diti(handle->io, info.size, &handle->disc_title);
                break;

            case DSDIFF_CHUNK_MARK:
                ret = dsdiff_chunk_read_mark(handle->io, info.size, &marker);
                if (ret == DSDIFF_SUCCESS) {
                    ret = dsdiff_marker_list_add(&handle->markers, &marker, handle->sample_rate);
                    sa_free(marker.marker_text);
                }
                break;

            default:
                break;
        }

        if (ret == DSDIFF_SUCCESS) {
            ret = dsdiff_io_set_position(handle->io, info.next);
        }
        if (ret != DSDIFF_SUCCESS) {
            return ret;
        }
    }

    return ret == DSDIFF_ERROR_END_OF_DATA ? DSDIFF_SUCCESS : ret;
}

/* =============================================================================
 * Internal: Utility Functions
 * ===========================================================================*/

static void dsdiff_timecode_normalize(dsdiff_timecode_t *timecode, uint32_t sample_rate) {
    uint64_t total_seconds, total_minutes, total_hours;

    if (!timecode || sample_rate == 0) {
        return;
    }

    total_seconds = (timecode->samples / sample_rate);
    timecode->samples = (timecode->samples % sample_rate);

    total_seconds += timecode->seconds;
    total_minutes = total_seconds / 60;
    timecode->seconds = (uint8_t)(total_seconds % 60);

    total_minutes += timecode->minutes;
    total_hours = total_minutes / 60;
    timecode->minutes = (uint8_t)(total_minutes % 60);

    total_hours += timecode->hours;
    timecode->hours = (uint16_t)total_hours;
}

/* =============================================================================
 * Error Handling
 * ===========================================================================*/

const char *dsdiff_error_string(int error_code) {
    switch (error_code) {
        case DSDIFF_SUCCESS:
            return "Success";

        /* File state errors */
        case DSDIFF_ERROR_ALREADY_OPEN:
            return "File already open";
        case DSDIFF_ERROR_NOT_OPEN:
            return "File not open";
        case DSDIFF_ERROR_MODE_READ_ONLY:
            return "File is open for reading only";
        case DSDIFF_ERROR_MODE_WRITE_ONLY:
            return "File is open for writing only";

        /* File format errors */
        case DSDIFF_ERROR_INVALID_FILE:
            return "Invalid DSDIFF file";
        case DSDIFF_ERROR_INVALID_VERSION:
            return "Invalid DSDIFF version";
        case DSDIFF_ERROR_UNSUPPORTED_COMPRESSION:
            return "Unsupported compression type";
        case DSDIFF_ERROR_UNEXPECTED_EOF:
            return "Unexpected end of file";
        case DSDIFF_ERROR_INVALID_CHUNK:
            return "Invalid chunk structure";

        /* I/O errors */
        case DSDIFF_ERROR_READ_FAILED:
            return "Read error";
        case DSDIFF_ERROR_WRITE_FAILED:
            return "Write error";
        case DSDIFF_ERROR_SEEK_FAILED:
            return "Seek error";
        case DSDIFF_ERROR_END_OF_DATA:
            return "End of sound data reached";
        case DSDIFF_ERROR_MAX_FILE_SIZE:
            return "Maximum file size exceeded";
        case DSDIFF_ERROR_FILE_NOT_FOUND:
            return "File not found";
        case DSDIFF_ERROR_FILE_CREATE_FAILED:
            return "Cannot create file";

        /* Missing metadata errors */
        case DSDIFF_ERROR_NO_CHANNEL_INFO:
            return "No channel information";
        case DSDIFF_ERROR_NO_TIMECODE:
            return "No timecode information";
        case DSDIFF_ERROR_NO_LSCONFIG:
            return "No loudspeaker configuration";
        case DSDIFF_ERROR_NO_COMMENT:
            return "No comment at index";
        case DSDIFF_ERROR_NO_EMID:
            return "No edited master ID";
        case DSDIFF_ERROR_NO_ARTIST:
            return "No disc artist";
        case DSDIFF_ERROR_NO_TITLE:
            return "No disc title";
        case DSDIFF_ERROR_NO_MARKER:
            return "No marker at index";
        case DSDIFF_ERROR_NO_CRC:
            return "No CRC data";
        case DSDIFF_ERROR_NO_MANUFACTURER:
            return "No manufacturer data";
        case DSDIFF_ERROR_NO_TRACK_ID3:
            return "No ID3 tag for track";

        /* Validation errors */
        case DSDIFF_ERROR_INVALID_ARG:
            return "Invalid argument";
        case DSDIFF_ERROR_OUT_OF_MEMORY:
            return "Out of memory";
        case DSDIFF_ERROR_INVALID_CHANNELS:
            return "Invalid channel configuration";
        case DSDIFF_ERROR_INVALID_TIMECODE:
            return "Invalid timecode";
        case DSDIFF_ERROR_INVALID_MODE:
            return "Invalid file mode";
        case DSDIFF_ERROR_BUFFER_TOO_SMALL:
            return "Buffer too small";
        case DSDIFF_ERROR_TRACK_INDEX_INVALID:
            return "Invalid track index";

        /* Operation errors */
        case DSDIFF_ERROR_POST_CREATE_FORBIDDEN:
            return "Operation not allowed after file creation";
        case DSDIFF_ERROR_CHUNK_LOCKED:
            return "Chunk is locked and cannot be modified";

        /* Format mismatch errors */
        case DSDIFF_ERROR_REQUIRES_DSD:
            return "Operation requires DSD format";
        case DSDIFF_ERROR_REQUIRES_DST:
            return "Operation requires DST format";
        case DSDIFF_ERROR_CRC_ALREADY_PRESENT:
            return "CRC data already present";
        case DSDIFF_ERROR_NO_DST_INDEX:
            return "No DST frame index available";

        default:
            return "Unknown error";
    }
}
