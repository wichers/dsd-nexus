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

#include "dsf_io.h"

#include <libsautil/compat.h>
#include <libsautil/sastring.h>

#include <stdlib.h>
#include <string.h>
#include <stdio.h>

#include <errno.h>
#include <sys/stat.h>

/* =============================================================================
 * File Operations
 * ===========================================================================*/

static int open_error(void) {
    return errno == ENOENT ? DSF_ERROR_FILE_NOT_FOUND : DSF_ERROR_GENERIC;
}

int dsf_io_open_write(dsf_io_t *io, const char *filename) {
    if (!io || !filename) {
        return DSF_ERROR_INVALID_PARAMETER;
    }

    sa_strlcpy(io->filename, filename, sizeof(io->filename));
    io->mode = DSF_FILE_MODE_WRITE;

    io->file = sa_fopen(filename, "wb");
    if (io->file == NULL) {
        return DSF_ERROR_CANNOT_CREATE_FILE;
    }

    return DSF_SUCCESS;
}

int dsf_io_open_read(dsf_io_t *io, const char *filename) {
    if (!io || !filename) {
        return DSF_ERROR_INVALID_PARAMETER;
    }

    sa_strlcpy(io->filename, filename, sizeof(io->filename));
    io->mode = DSF_FILE_MODE_READ;

    io->file = sa_fopen(filename, "rb");
    if (io->file == NULL) {
        return open_error();
    }

    return DSF_SUCCESS;
}

int dsf_io_open_modify(dsf_io_t *io, const char *filename) {
    if (!io || !filename) {
        return DSF_ERROR_INVALID_PARAMETER;
    }

    sa_strlcpy(io->filename, filename, sizeof(io->filename));
    io->mode = DSF_FILE_MODE_MODIFY;

    io->file = sa_fopen(filename, "r+b");
    if (io->file == NULL) {
        return open_error();
    }

    return DSF_SUCCESS;
}

int dsf_io_close(dsf_io_t *io) {
    int ret = DSF_SUCCESS;

    if (!io) {
        return DSF_ERROR_INVALID_PARAMETER;
    }

    if (io->file) {
        /* Buffered data can still fail to reach the disk here */
        if (fclose(io->file) != 0 && io->mode != DSF_FILE_MODE_READ) {
            ret = DSF_ERROR_WRITE;
        }
        io->file = NULL;
    }

    return ret;
}

int dsf_io_get_filename(dsf_io_t *io, char *filename, size_t buffer_size) {
    if (!io || !filename || buffer_size == 0) {
        return DSF_ERROR_INVALID_PARAMETER;
    }

    sa_strlcpy(filename, io->filename, buffer_size);
    return DSF_SUCCESS;
}

/* =============================================================================
 * Position Operations
 * ===========================================================================*/

int dsf_io_get_position(dsf_io_t *io, uint64_t *position) {
    if (!io || !io->file || !position) {
        return DSF_ERROR_INVALID_PARAMETER;
    }

    int64_t pos = sa_ftell64(io->file);
    if (pos < 0) {
        return DSF_ERROR_SEEK;
    }
    *position = (uint64_t)pos;
    return DSF_SUCCESS;
}

int dsf_io_set_position(dsf_io_t *io, uint64_t position) {
    if (!io || !io->file) {
        return DSF_ERROR_INVALID_PARAMETER;
    }

    if (sa_fseek64(io->file, (int64_t)position, SEEK_SET) != 0) {
        /* A seek writes what is still buffered, so it can also fail because the disk is full */
        return io->mode != DSF_FILE_MODE_READ && ferror(io->file) ? DSF_ERROR_WRITE
                                                                  : DSF_ERROR_SEEK;
    }
    return DSF_SUCCESS;
}

int dsf_io_truncate(dsf_io_t *io) {
    uint64_t position;
    int ret;

    ret = dsf_io_get_position(io, &position);
    if (ret != DSF_SUCCESS) {
        return ret;
    }

    if (fflush(io->file) != 0 || sa_chsize(sa_fileno(io->file), (int64_t)position) != 0) {
        return DSF_ERROR_WRITE;
    }

    return DSF_SUCCESS;
}

int dsf_io_flush(dsf_io_t *io) {
    if (!io || !io->file) {
        return DSF_ERROR_INVALID_PARAMETER;
    }

    return fflush(io->file) == 0 ? DSF_SUCCESS : DSF_ERROR_WRITE;
}

int dsf_io_get_file_size(dsf_io_t *io, uint64_t *size) {
    if (!io || !io->file || !size) {
        return DSF_ERROR_INVALID_PARAMETER;
    }

    struct sa_stat_s buf;
    if (sa_fstat(sa_fileno(io->file), &buf) != 0) {
        return DSF_ERROR_GENERIC;
    }
    *size = (uint64_t)buf.st_size;

    return DSF_SUCCESS;
}

/* =============================================================================
 * Integer I/O Operations
 * ===========================================================================*/

int dsf_io_read_uint32_le(dsf_io_t *io, uint32_t *data) {
    uint32_t value;
    size_t bytes_read;

    if (!io || !io->file || !data) {
        return DSF_ERROR_INVALID_PARAMETER;
    }

    bytes_read = fread(&value, 1, 4, io->file);
    if (bytes_read != 4) {
        return DSF_ERROR_READ;
    }

    *data = sa_le2ne32(value);
    return DSF_SUCCESS;
}

int dsf_io_write_uint32_le(dsf_io_t *io, uint32_t data) {
    uint32_t value;
    size_t bytes_written;

    if (!io || !io->file) {
        return DSF_ERROR_INVALID_PARAMETER;
    }

    value = sa_le2ne32(data);

    bytes_written = fwrite(&value, 1, 4, io->file);
    if (bytes_written != 4) {
        return DSF_ERROR_WRITE;
    }

    return DSF_SUCCESS;
}

int dsf_io_read_uint64_le(dsf_io_t *io, uint64_t *data) {
    uint64_t value;
    size_t bytes_read;

    if (!io || !io->file || !data) {
        return DSF_ERROR_INVALID_PARAMETER;
    }

    bytes_read = fread(&value, 1, 8, io->file);
    if (bytes_read != 8) {
        return DSF_ERROR_READ;
    }

    *data = sa_le2ne64(value);
    return DSF_SUCCESS;
}

int dsf_io_write_uint64_le(dsf_io_t *io, uint64_t data) {
    uint64_t value;
    size_t bytes_written;

    if (!io || !io->file) {
        return DSF_ERROR_INVALID_PARAMETER;
    }

    value = sa_le2ne64(data);

    bytes_written = fwrite(&value, 1, 8, io->file);
    if (bytes_written != 8) {
        return DSF_ERROR_WRITE;
    }

    return DSF_SUCCESS;
}

/* =============================================================================
 * Raw Byte Operations
 * ===========================================================================*/

int dsf_io_read_bytes(dsf_io_t *io, uint8_t *buffer, size_t num_bytes) {
    if (!io || !io->file || !buffer) {
        return DSF_ERROR_INVALID_PARAMETER;
    }

    return fread(buffer, 1, num_bytes, io->file) == num_bytes ? DSF_SUCCESS : DSF_ERROR_READ;
}

int dsf_io_write_bytes(dsf_io_t *io, const uint8_t *buffer, size_t num_bytes) {
    if (!io || !io->file || !buffer) {
        return DSF_ERROR_INVALID_PARAMETER;
    }

    return fwrite(buffer, 1, num_bytes, io->file) == num_bytes ? DSF_SUCCESS : DSF_ERROR_WRITE;
}
