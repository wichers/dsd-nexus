/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief DSDIFF chunk I/O operations
 * This module handles reading and writing of all DSDIFF chunk types.
 * DSDIFF uses a hierarchical chunk structure similar to AIFF/RIFF but
 * with 8-byte chunk sizes.
 * Chunk Hierarchy:
 * - FRM8 (top-level container)
 *   - FVER (format version)
 *   - PROP (properties container)
 *     - FS (sample rate)
 *     - CHNL (channels)
 *     - CMPR (compression)
 *     - ABSS (absolute start time, optional)
 *     - LSCO (loudspeaker config, optional)
 *   - SND/DST (audio data container)
 *     - FRTE (DST frame rate, if DST)
 *     - DSTF/DSTC (DST frames and CRCs)
 *   - DSTI (DST index, optional)
 *   - COMT (comments, optional)
 *   - DIIN (detailed info container, optional)
 *     - EMID (edited master ID)
 *     - DSDMARK (DSD markers)
 *     - DIAR (disc artist)
 *     - DITI (disc title)
 *   - MANF (manufacturer specific, optional, must follow sound data)
 * References:
 * - DSDIFF_1.5_file_format_specification.pdf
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

#ifndef LIBDSDIFF_DSDIFF_CHUNKS_H
#define LIBDSDIFF_DSDIFF_CHUNKS_H

#include "dsdiff_types.h"
#include "dsdiff_io.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Opaque chunk file handle (internal use)
 */
typedef dsdiff_io_t dsdiff_chunk_t;

/** Chunk id and 64-bit size */
#define DSDIFF_CHUNK_HEADER_SIZE 12
/** Fixed part of one COMT entry, before its text */
#define DSDIFF_COMMENT_HEADER_SIZE 14
/** Fixed part of a MARK chunk, before its text */
#define DSDIFF_MARKER_HEADER_SIZE 22
/** One DSTI entry on disk */
#define DSDIFF_INDEX_ENTRY_SIZE 12

/**
 * @brief Location of a chunk in the file
 *
 * Positions are absolute file offsets.
 */
typedef struct {
    dsdiff_chunk_type_t type;
    uint64_t header_pos;
    uint64_t size;       /**< Size field: data without header and pad byte */
    uint64_t data_start;
    uint64_t data_end;
    uint64_t next;       /**< Position of the following chunk */
} dsdiff_chunk_info_t;

/**
 * @brief Open a file
 *
 * @param chunk Receives the chunk file handle; close with dsdiff_chunk_file_close()
 * @param filename File path
 * @param mode Read, write or modify
 * @return 0 on success, negative error code on failure
 */
int dsdiff_chunk_file_open(dsdiff_chunk_t **chunk, const char *filename, dsdiff_file_mode_t mode);

/**
 * @brief Close the file and free the handle
 *
 * @param chunk Chunk file handle, invalid afterwards
 * @return 0 on success, negative error code if buffered data could not be written
 */
int dsdiff_chunk_file_close(dsdiff_chunk_t *chunk);

/* =============================================================================
 * Chunk Operations
 * ===========================================================================*/

/**
 * @brief Read a chunk header without checking the size
 *
 * For the outermost chunk, whose limit is the file itself. Leaves
 * data_end and next unset.
 *
 * @param chunk Chunk file handle, positioned at a chunk
 * @param info Receives type, header_pos, size and data_start
 * @return 0 on success, negative error code on failure
 */
int dsdiff_chunk_read_header(dsdiff_chunk_t *chunk, dsdiff_chunk_info_t *info);

/**
 * @brief Read the header of the next chunk inside a container
 *
 * Leaves the file at the start of the chunk data. The body readers below take
 * info->size and never read beyond it, whatever lengths the data claims. Seek
 * to info->next to get to the following chunk.
 *
 * @param chunk Chunk file handle, positioned at a chunk
 * @param parent_end File position where the container ends
 * @param info Receives the location of the chunk
 * @return 0 on success, DSDIFF_ERROR_END_OF_DATA at the end of the container,
 *         DSDIFF_ERROR_INVALID_CHUNK if the chunk reaches beyond the container
 */
int dsdiff_chunk_next(dsdiff_chunk_t *chunk, uint64_t parent_end, dsdiff_chunk_info_t *info);

/**
 * @brief Write a chunk header
 *
 * @param chunk Chunk file handle
 * @param fourcc Chunk id
 * @param size Chunk data size; use dsdiff_chunk_patch_size() if not known yet
 * @param header_pos Receives the position of the header
 * @return 0 on success, negative error code on failure
 */
int dsdiff_chunk_write_header(dsdiff_chunk_t *chunk, uint32_t fourcc, uint64_t size,
                              uint64_t *header_pos);

/**
 * @brief Overwrite the size of a chunk
 *
 * Moves the file position.
 *
 * @param chunk Chunk file handle
 * @param header_pos Position of the chunk header
 * @param size Chunk data size
 * @return 0 on success, negative error code on failure
 */
int dsdiff_chunk_patch_size(dsdiff_chunk_t *chunk, uint64_t header_pos, uint64_t size);

/* =============================================================================
 * Top-Level Chunks
 * ===========================================================================*/

/**
 * @brief Write FRM8 chunk header and form type
 *
 * @param chunk Chunk file handle
 * @param chunk_size Chunk data size (0 = unknown, will update later)
 * @return 0 on success, negative error code on failure
 */
int dsdiff_chunk_write_frm8_header(dsdiff_chunk_t *chunk, uint64_t chunk_size);

/**
 * @brief Read FVER chunk (Format Version)
 *
 * Contains the DSDIFF format version number.
 *
 * @param chunk Chunk file handle
 * @param size Chunk data size
 * @param version Pointer to receive version (e.g., 0x01050000 = v1.5.0.0)
 * @return 0 on success, negative error code on failure
 */
int dsdiff_chunk_read_fver(dsdiff_chunk_t *chunk, uint64_t size,
                           uint32_t *version);

/**
 * @brief Write FVER chunk
 *
 * @param chunk Chunk file handle
 * @param version Version number
 * @return 0 on success, negative error code on failure
 */
int dsdiff_chunk_write_fver(dsdiff_chunk_t *chunk, uint32_t version);

/* =============================================================================
 * Property Chunks (inside PROP container)
 * ===========================================================================*/

/**
 * @brief Read the property type at the start of the PROP chunk
 *
 * @param chunk Chunk file handle
 * @param size Chunk data size
 * @return 0 for a sound property chunk, negative error code otherwise
 */
int dsdiff_chunk_read_prop_type(dsdiff_chunk_t *chunk, uint64_t size);

/**
 * @brief Write PROP chunk header
 *
 * @param chunk Chunk file handle
 * @param chunk_size Chunk data size (0 = unknown)
 * @return 0 on success, negative error code on failure
 */
int dsdiff_chunk_write_prop_header(dsdiff_chunk_t *chunk, uint64_t chunk_size);

/**
 * @brief Read FS chunk (Sample Rate)
 *
 * @param chunk Chunk file handle
 * @param size Chunk data size
 * @param sample_rate Pointer to receive sample rate in Hz
 * @return 0 on success, negative error code on failure
 */
int dsdiff_chunk_read_fs(dsdiff_chunk_t *chunk, uint64_t size,
                         uint32_t *sample_rate);

/**
 * @brief Write FS chunk
 *
 * @param chunk Chunk file handle
 * @param sample_rate Sample rate in Hz (e.g., 2822400 = 64×44.1kHz)
 * @return 0 on success, negative error code on failure
 */
int dsdiff_chunk_write_fs(dsdiff_chunk_t *chunk, uint32_t sample_rate);

/**
 * @brief Read CHNL chunk (Channels)
 *
 * @param chunk Chunk file handle
 * @param size Chunk data size
 * @param channel_count Receives the channel count, at least 1
 * @param channel_ids Receives the allocated channel ids, freed by the caller
 * @return 0 on success, negative error code on failure
 */
int dsdiff_chunk_read_chnl(dsdiff_chunk_t *chunk, uint64_t size,
                            uint16_t *channel_count,
                            dsdiff_channel_id_t **channel_ids);

/**
 * @brief Get the on-disk code of a channel id
 *
 * @param channel_id Channel id
 * @param fourcc Receives the code
 * @return 0 on success, DSDIFF_ERROR_INVALID_CHANNELS if the id has no code
 */
int dsdiff_channel_id_to_fourcc(dsdiff_channel_id_t channel_id, uint32_t *fourcc);

/**
 * @brief Write CHNL chunk
 *
 * @param chunk Chunk file handle
 * @param channel_count Number of channels
 * @param channel_ids Array of channel IDs
 * @return 0 on success, negative error code on failure
 */
int dsdiff_chunk_write_chnl(dsdiff_chunk_t *chunk, uint16_t channel_count,
                             const dsdiff_channel_id_t *channel_ids);

/**
 * @brief Read CMPR chunk (Compression Type)
 *
 * @param chunk Chunk file handle
 * @param size Chunk data size
 * @param compression_type Receives the compression type
 * @return 0 on success, DSDIFF_ERROR_UNSUPPORTED_COMPRESSION for an unknown
 *         type, other negative error code on failure
 */
int dsdiff_chunk_read_cmpr(dsdiff_chunk_t *chunk, uint64_t size,
                            dsdiff_audio_type_t *compression_type);

/**
 * @brief Write CMPR chunk
 *
 * @param chunk Chunk file handle
 * @param compression_type Compression type
 * @param compression_name Compression name string
 * @return 0 on success, negative error code on failure
 */
int dsdiff_chunk_write_cmpr(dsdiff_chunk_t *chunk,
                             dsdiff_audio_type_t compression_type,
                             const char *compression_name);

/**
 * @brief Read ABSS chunk (Absolute Start Time)
 *
 * @param chunk Chunk file handle
 * @param size Chunk data size
 * @param timecode Pointer to receive start timecode
 * @return 0 on success, negative error code on failure
 */
int dsdiff_chunk_read_abss(dsdiff_chunk_t *chunk, uint64_t size,
                           dsdiff_timecode_t *timecode);

/**
 * @brief Write ABSS chunk
 *
 * @param chunk Chunk file handle
 * @param timecode Start timecode
 * @return 0 on success, negative error code on failure
 */
int dsdiff_chunk_write_abss(dsdiff_chunk_t *chunk,
                             const dsdiff_timecode_t *timecode);

/**
 * @brief Read LSCO chunk (Loudspeaker Configuration)
 *
 * @param chunk Chunk file handle
 * @param size Chunk data size
 * @param loudspeaker_config Pointer to receive loudspeaker configuration
 * @return 0 on success, negative error code on failure
 */
int dsdiff_chunk_read_lsco(dsdiff_chunk_t *chunk, uint64_t size,
                           dsdiff_loudspeaker_config_t *loudspeaker_config);

/**
 * @brief Write LSCO chunk
 *
 * @param chunk Chunk file handle
 * @param loudspeaker_config Loudspeaker configuration
 * @return 0 on success, negative error code on failure
 */
int dsdiff_chunk_write_lsco(dsdiff_chunk_t *chunk,
                             dsdiff_loudspeaker_config_t loudspeaker_config);

/* =============================================================================
 * Sound Data Chunks
 * ===========================================================================*/

/**
 * @brief Read FRTE chunk (DST Frame Information)
 *
 * @param chunk Chunk file handle
 * @param size Chunk data size
 * @param num_frames Pointer to receive number of DST frames
 * @param frame_rate Pointer to receive frame rate (typically 75)
 * @return 0 on success, negative error code on failure
 */
int dsdiff_chunk_read_frte(dsdiff_chunk_t *chunk, uint64_t size,
                           uint32_t *frame_count,
                            uint16_t *frame_rate);

/**
 * @brief Write FRTE chunk
 *
 * @param chunk Chunk file handle
 * @param num_frames Number of DST frames
 * @param frame_rate Frame rate (typically 75 fps)
 * @return 0 on success, negative error code on failure
 */
int dsdiff_chunk_write_frte(dsdiff_chunk_t *chunk, uint32_t frame_count,
                             uint16_t frame_rate);

/**
 * @brief Write DSTF chunk
 *
 * @param chunk Chunk file handle
 * @param num_bytes Frame size in bytes
 * @param sound_data Frame data
 * @param cur_file_pos Pointer to receive current file position after write
 * @return 0 on success, negative error code on failure
 */
int dsdiff_chunk_write_dstf(dsdiff_chunk_t *chunk, size_t frame_size,
                             const uint8_t *frame_data, uint64_t *position);

/**
 * @brief Write DSTC chunk
 *
 * @param chunk Chunk file handle
 * @param num_bytes CRC size in bytes
 * @param crc_data CRC data
 * @return 0 on success, negative error code on failure
 */
int dsdiff_chunk_write_dstc(dsdiff_chunk_t *chunk, size_t crc_size,
                             const uint8_t *crc_data);

/**
 * @brief Read DSTI chunk entries from the current position
 *
 * @param chunk Chunk file handle
 * @param frame_count Number of entries to read
 * @param indexes Array to receive index entries
 * @return 0 on success, negative error code on failure
 */
int dsdiff_chunk_read_dsti_contents(dsdiff_chunk_t *chunk,
                                     uint64_t frame_count,
                                     dsdiff_index_t *indexes);

/**
 * @brief Write DSTI chunk contents
 *
 * @param chunk Chunk file handle
 * @param num_frames Number of frames in index
 * @param indexes Array of index entries
 * @return 0 on success, negative error code on failure
 */
int dsdiff_chunk_write_dsti_contents(dsdiff_chunk_t *chunk,
                                      uint64_t frame_count,
                                      const dsdiff_index_t *indexes);

/* =============================================================================
 * Comment Chunk
 * ===========================================================================*/

/**
 * @brief Read COMT chunk (Comments)
 *
 * Reads all comments from the chunk.
 * The comments array is allocated and must be freed by caller.
 *
 * @param chunk Chunk file handle
 * @param size Chunk data size
 * @param comment_count Pointer to receive number of comments
 * @param comments Pointer to receive allocated comments array
 * @return 0 on success, negative error code on failure
 */
int dsdiff_chunk_read_comt(dsdiff_chunk_t *chunk, uint64_t size,
                           uint16_t *comment_count,
                            dsdiff_comment_t **comments);

/**
 * @brief Free a comments array and its texts
 *
 * @param comments Comments, may be NULL
 * @param comment_count Number of comments
 */
void dsdiff_comments_free(dsdiff_comment_t *comments, uint16_t comment_count);

/**
 * @brief Write COMT chunk
 *
 * @param chunk Chunk file handle
 * @param comment_count Number of comments
 * @param comments Array of comments
 * @return 0 on success, negative error code on failure
 */
int dsdiff_chunk_write_comt(dsdiff_chunk_t *chunk, uint16_t comment_count,
                             const dsdiff_comment_t *comments);

/* =============================================================================
 * Detailed Information Chunks (inside DIIN container)
 * ===========================================================================*/

/**
 * @brief Read EMID chunk (Edited Master ID)
 *
 * @param chunk Chunk file handle
 * @param size Chunk data size
 * @param emid Pointer to receive allocated EMID string
 * @return 0 on success, negative error code on failure
 */
int dsdiff_chunk_read_emid(dsdiff_chunk_t *chunk, uint64_t size,
                           char **emid);

/**
 * @brief Write EMID chunk
 *
 * @param chunk Chunk file handle
 * @param emid EMID string
 * @return 0 on success, negative error code on failure
 */
int dsdiff_chunk_write_emid(dsdiff_chunk_t *chunk, size_t text_length, const char *emid);

/**
 * @brief Read DSDMARK chunk (DSD Marker)
 *
 * @param chunk Chunk file handle
 * @param size Chunk data size
 * @param marker Pointer to receive marker
 * @return 0 on success, negative error code on failure
 */
int dsdiff_chunk_read_mark(dsdiff_chunk_t *chunk, uint64_t size,
                           dsdiff_marker_t *marker);

/**
 * @brief Write DSDMARK chunk
 *
 * @param chunk Chunk file handle
 * @param marker Marker to write
 * @return 0 on success, negative error code on failure
 */
int dsdiff_chunk_write_mark(dsdiff_chunk_t *chunk,
                                const dsdiff_marker_t *marker);

/**
 * @brief Read DIAR chunk (Disc Artist)
 *
 * @param chunk Chunk file handle
 * @param size Chunk data size
 * @param artist Pointer to receive allocated artist string
 * @return 0 on success, negative error code on failure
 */
int dsdiff_chunk_read_diar(dsdiff_chunk_t *chunk, uint64_t size,
                           char **artist);

/**
 * @brief Write DIAR chunk
 *
 * @param chunk Chunk file handle
 * @param artist Artist string
 * @return 0 on success, negative error code on failure
 */
int dsdiff_chunk_write_diar(dsdiff_chunk_t *chunk, size_t text_length, const char *artist);

/**
 * @brief Read DITI chunk (Disc Title)
 *
 * @param chunk Chunk file handle
 * @param size Chunk data size
 * @param title Pointer to receive allocated title string
 * @return 0 on success, negative error code on failure
 */
int dsdiff_chunk_read_diti(dsdiff_chunk_t *chunk, uint64_t size,
                           char **title);

/**
 * @brief Write DITI chunk
 *
 * @param chunk Chunk file handle
 * @param title Title string
 * @return 0 on success, negative error code on failure
 */
int dsdiff_chunk_write_diti(dsdiff_chunk_t *chunk, size_t text_length, const char *title);

/**
 * @brief Write ID3 chunk
 *
 * @param chunk Chunk file handle
 * @param tag_data ID3 tag data
 * @param tag_size Size of ID3 tag in bytes, 0 for a place without a tag
 * @return 0 on success, negative error code on failure
 */
int dsdiff_chunk_write_id3(dsdiff_chunk_t *chunk, uint8_t *tag_data, uint32_t tag_size);

/**
 * @brief Read chunk data as is
 *
 * @param chunk Chunk file handle
 * @param size Number of bytes to read
 * @param out_data Receives the allocated data, NULL if size is 0
 * @param out_size Receives the size of the data
 * @return 0 on success, negative error code on failure
 */
int dsdiff_chunk_read_blob(dsdiff_chunk_t *chunk, uint64_t size,
                           uint8_t **out_data, uint32_t *out_size);

/* =============================================================================
 * Manufacturer Specific Chunk
 * ===========================================================================*/

/**
 * @brief Read MANF chunk (Manufacturer Specific)
 *
 * @param chunk Chunk file handle
 * @param size Chunk data size
 * @param man_id Buffer to receive 4-byte manufacturer ID
 * @param data Pointer to receive allocated data buffer
 * @param data_size Pointer to receive data size
 * @return 0 on success, negative error code on failure
 */
int dsdiff_chunk_read_manf(dsdiff_chunk_t *chunk, uint64_t size,
                           uint8_t *man_id,
                           uint8_t **data, uint32_t *data_size);

/**
 * @brief Write MANF chunk
 *
 * @param chunk Chunk file handle
 * @param man_id 4-byte manufacturer ID
 * @param data Manufacturer data
 * @param data_size Size of data in bytes
 * @return 0 on success, negative error code on failure
 */
int dsdiff_chunk_write_manf(dsdiff_chunk_t *chunk, const uint8_t *man_id,
                            const uint8_t *data, uint32_t data_size);


#ifdef __cplusplus
}
#endif

#endif /* LIBDSDIFF_DSDIFF_CHUNKS_H */
