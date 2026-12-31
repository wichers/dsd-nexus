/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Writes WAV files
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

#ifndef LIBDSDPIPE_WAV_FILE_H
#define LIBDSDPIPE_WAV_FILE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct dsdpipe_wav_format_s {
    uint32_t sample_rate;
    uint16_t channels;
    uint16_t bits;                  /**< 32 for float, others for integers */
    bool is_rf64;                   /**< For more than the 4 GiB of a RIFF file */
} dsdpipe_wav_format_t;

typedef struct dsdpipe_wav_text_s {
    const char *id;                 /**< Name of the INFO chunk, such as "INAM" */
    const char *text;               /**< Nothing is written if it is NULL or empty */
} dsdpipe_wav_text_t;

/** A file that is written, zeroed if there is none */
typedef struct dsdpipe_wav_file_s {
    FILE *file;
    bool is_rf64;
    int64_t data_start;
} dsdpipe_wav_file_t;

/**
 * @brief Create a file and write what comes before the audio
 *
 * An error while writing shows up in dsdpipe_wav_close().
 *
 * @return DSDPIPE_OK, or DSDPIPE_ERROR_FILE_CREATE
 */
int dsdpipe_wav_create(dsdpipe_wav_file_t *wav, const char *path,
                       const dsdpipe_wav_format_t *format,
                       const dsdpipe_wav_text_t *texts, size_t text_count);

/**
 * @brief Append samples in the byte order of the file
 * @return DSDPIPE_OK, or DSDPIPE_ERROR_FILE_WRITE
 */
int dsdpipe_wav_write(dsdpipe_wav_file_t *wav, const void *data, size_t size);

/**
 * @brief Write the sizes and close the file; does nothing if there is none
 * @return DSDPIPE_OK, or DSDPIPE_ERROR_FILE_WRITE
 */
int dsdpipe_wav_close(dsdpipe_wav_file_t *wav);

#ifdef __cplusplus
}
#endif

#endif /* LIBDSDPIPE_WAV_FILE_H */
