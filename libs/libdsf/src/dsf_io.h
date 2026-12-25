/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief DSF I/O abstraction layer
 * This module provides endian-aware file I/O operations for reading and
 * writing DSF files. It handles:
 * - File open/close/seek operations
 * - Endian conversion (little-endian)
 * - Chunk ID operations
 * - Byte-level I/O with buffering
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

#ifndef LIBDSF_DSF_IO_H
#define LIBDSF_DSF_IO_H

#include <libdsf/dsf.h>

#include "dsf_types.h"

#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

/* =============================================================================
 * I/O Handle Structure
 * ===========================================================================*/

struct dsf_io_s {
    FILE *file;
    char filename[DSF_MAX_STR_SIZE];
    dsf_file_mode_t mode;
};

/* =============================================================================
 * Types
 * ===========================================================================*/

/**
 * @brief Opaque I/O handle (internal use)
 */
typedef struct dsf_io_s dsf_io_t;

/* =============================================================================
 * File Operations
 * ===========================================================================*/

/**
 * @brief Open file for writing
 *
 * @param io Pointer to I/O handle (will be allocated)
 * @param filename File path
 * @return 0 on success, negative error code on failure
 */
int dsf_io_open_write(dsf_io_t *io, const char *filename);

/**
 * @brief Open file for reading
 *
 * @param io Pointer to I/O handle (will be allocated)
 * @param filename File path
 * @return 0 on success, negative error code on failure
 */
int dsf_io_open_read(dsf_io_t *io, const char *filename);

/**
 * @brief Open file for modification (read/write metadata)
 *
 * @param io Pointer to I/O handle (will be allocated)
 * @param filename File path
 * @return 0 on success, negative error code on failure
 */
int dsf_io_open_modify(dsf_io_t *io, const char *filename);

/**
 * @brief Close file
 *
 * @param io I/O handle
 * @return 0 on success, DSF_ERROR_WRITE if buffered data could not be written
 */
int dsf_io_close(dsf_io_t *io);

/**
 * @brief Get filename
 *
 * @param io I/O handle
 * @param filename Buffer to receive filename
 * @param buffer_size Size of buffer
 * @return 0 on success, negative error code on failure
 */
int dsf_io_get_filename(dsf_io_t *io, char *filename, size_t buffer_size);

/* =============================================================================
 * Position Operations
 * ===========================================================================*/

/**
 * @brief Get current file position
 *
 * @param io I/O handle
 * @param position Pointer to receive position
 * @return 0 on success, negative error code on failure
 */
int dsf_io_get_position(dsf_io_t *io, uint64_t *position);

/**
 * @brief Move to an absolute file position
 */
int dsf_io_set_position(dsf_io_t *io, uint64_t position);

/**
 * @brief Write out buffered data and end the file at the current position
 */
int dsf_io_truncate(dsf_io_t *io);

/**
 * @brief Write out buffered data
 */
int dsf_io_flush(dsf_io_t *io);

/**
 * @brief Get file size
 *
 * @param io I/O handle
 * @param size Pointer to receive file size
 * @return 0 on success, negative error code on failure
 */
int dsf_io_get_file_size(dsf_io_t *io, uint64_t *size);

/* =============================================================================
 * Integer I/O Operations (with endian conversion)
 * ===========================================================================*/

/**
 * @brief Read 32-bit unsigned integer (little-endian)
 *
 * @param io I/O handle
 * @param data Pointer to receive data
 * @return 0 on success, negative error code on failure
 */
int dsf_io_read_uint32_le(dsf_io_t *io, uint32_t *data);

/**
 * @brief Write 32-bit unsigned integer (little-endian)
 *
 * @param io I/O handle
 * @param data Data to write
 * @return 0 on success, negative error code on failure
 */
int dsf_io_write_uint32_le(dsf_io_t *io, uint32_t data);

/**
 * @brief Read 64-bit unsigned integer (little-endian)
 *
 * @param io I/O handle
 * @param data Pointer to receive data
 * @return 0 on success, negative error code on failure
 */
int dsf_io_read_uint64_le(dsf_io_t *io, uint64_t *data);

/**
 * @brief Write 64-bit unsigned integer (little-endian)
 *
 * @param io I/O handle
 * @param data Data to write
 * @return 0 on success, negative error code on failure
 */
int dsf_io_write_uint64_le(dsf_io_t *io, uint64_t data);

/* =============================================================================
 * Raw Byte Operations
 * ===========================================================================*/

/**
 * @brief Read exactly num_bytes bytes
 *
 * @return 0 on success, DSF_ERROR_READ if there are fewer
 */
int dsf_io_read_bytes(dsf_io_t *io, uint8_t *buffer, size_t num_bytes);

/**
 * @brief Write exactly num_bytes bytes
 */
int dsf_io_write_bytes(dsf_io_t *io, const uint8_t *buffer, size_t num_bytes);

#ifdef __cplusplus
}
#endif

#endif /* LIBDSF_DSF_IO_H */
