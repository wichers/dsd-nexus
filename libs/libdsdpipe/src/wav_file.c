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

#include "wav_file.h"

#include "dsdpipe_internal.h"

#include <string.h>

#include <libsautil/compat.h>
#include <libsautil/sastring.h>

#define WAV_FORMAT_PCM        0x0001
#define WAV_FORMAT_FLOAT      0x0003
#define WAV_FORMAT_EXTENSIBLE 0xFFFE

/** Position of the 64-bit sizes in an RF64 file */
#define WAV_RF64_SIZES 20

/** Size field of a RIFF file whose size is somewhere else, or too large */
#define WAV_NO_SIZE 0xFFFFFFFFu

/** Write errors are found when the file is closed */
static void put_number(FILE *file, uint64_t value, int bytes)
{
    uint8_t data[8];

    for (int i = 0; i < bytes; i++) {
        data[i] = (uint8_t)(value >> (8 * i));
    }
    fwrite(data, 1, (size_t)bytes, file);
}

static void put_id(FILE *file, const char *id)
{
    fwrite(id, 1, 4, file);
}

/**
 * @brief Speakers of the channels, in the order that DSD formats store them
 *
 * They are front left and right, center, low frequency, rear left and right.
 *
 * @return 0 if the number of channels does not tell
 */
static uint32_t speaker_mask(uint16_t channels)
{
    switch (channels) {
    case 3: return 0x07;
    case 5: return 0x37;
    case 6: return 0x3F;
    default: return 0;
    }
}

static void put_format(FILE *file, const dsdpipe_wav_format_t *format)
{
    /* The part behind the type of the samples is the same in every GUID of a WAVE format */
    static const uint8_t guid_end[] = {
        0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71
    };
    const uint16_t type = format->bits == 32 ? WAV_FORMAT_FLOAT : WAV_FORMAT_PCM;
    const uint16_t block = (uint16_t)(format->channels * (format->bits / 8));
    const bool is_extensible = format->channels > 2;

    put_id(file, "fmt ");
    put_number(file, is_extensible ? 40 : 16, 4);
    put_number(file, is_extensible ? WAV_FORMAT_EXTENSIBLE : type, 2);
    put_number(file, format->channels, 2);
    put_number(file, format->sample_rate, 4);
    put_number(file, (uint64_t)format->sample_rate * block, 4);
    put_number(file, block, 2);
    put_number(file, format->bits, 2);
    if (is_extensible) {
        put_number(file, 22, 2);                /* Bytes that follow */
        put_number(file, format->bits, 2);      /* Valid bits */
        put_number(file, speaker_mask(format->channels), 4);
        put_number(file, type, 2);
        fwrite(guid_end, 1, sizeof(guid_end), file);
    }
}

static void put_texts(FILE *file, const dsdpipe_wav_text_t *texts, size_t count)
{
    size_t size = 4;

    for (size_t i = 0; i < count; i++) {
        const size_t length = texts[i].text ? strlen(texts[i].text) + 1 : 0;
        size += length > 1 ? 8 + length + length % 2 : 0;
    }
    if (size == 4) {
        return;
    }

    put_id(file, "LIST");
    put_number(file, size, 4);
    put_id(file, "INFO");
    for (size_t i = 0; i < count; i++) {
        const size_t length = texts[i].text ? strlen(texts[i].text) + 1 : 0;
        if (length > 1) {
            put_id(file, texts[i].id);
            put_number(file, length, 4);
            fwrite(texts[i].text, 1, length, file);
            put_number(file, 0, (int)(length % 2));
        }
    }
}

int dsdpipe_wav_create(dsdpipe_wav_file_t *wav, const char *path,
                       const dsdpipe_wav_format_t *format,
                       const dsdpipe_wav_text_t *texts, size_t text_count)
{
    FILE *file = sa_fopen(path, "wb");

    if (!file) {
        return DSDPIPE_ERROR_FILE_CREATE;
    }

    /* dsdpipe_wav_close() fills in the sizes that are 0 here */
    put_id(file, format->is_rf64 ? "RF64" : "RIFF");
    put_number(file, format->is_rf64 ? WAV_NO_SIZE : 0, 4);
    put_id(file, "WAVE");
    if (format->is_rf64) {
        put_id(file, "ds64");
        put_number(file, 28, 4);
        put_number(file, 0, 8);     /* Size of the file */
        put_number(file, 0, 8);     /* Size of the audio */
        put_number(file, 0, 8);     /* Samples, only for compressed audio */
        put_number(file, 0, 4);     /* Entries of a table with other sizes */
    }
    put_format(file, format);
    put_texts(file, texts, text_count);
    put_id(file, "data");
    put_number(file, format->is_rf64 ? WAV_NO_SIZE : 0, 4);

    wav->file = file;
    wav->is_rf64 = format->is_rf64;
    wav->data_start = sa_ftell64(file);
    return DSDPIPE_OK;
}

int dsdpipe_wav_write(dsdpipe_wav_file_t *wav, const void *data, size_t size)
{
    return fwrite(data, 1, size, wav->file) == size ? DSDPIPE_OK : DSDPIPE_ERROR_FILE_WRITE;
}

/**
 * @brief Write a number at a position in the header
 */
static bool replace_number(FILE *file, int64_t position, uint64_t value, int bytes)
{
    if (sa_fseek64(file, position, SEEK_SET) != 0) {
        return false;
    }
    put_number(file, value, bytes);
    return true;
}

static uint64_t riff_size(uint64_t size)
{
    return size > WAV_NO_SIZE ? WAV_NO_SIZE : size;
}

static bool write_sizes(const dsdpipe_wav_file_t *wav)
{
    const int64_t end = sa_ftell64(wav->file);
    if (wav->data_start < 0 || end < wav->data_start) {
        return false;
    }

    const uint64_t data_size = (uint64_t)(end - wav->data_start);
    const uint64_t file_size = (uint64_t)end + data_size % 2 - 8;
    put_number(wav->file, 0, (int)(data_size % 2));

    if (wav->is_rf64) {
        return replace_number(wav->file, WAV_RF64_SIZES, file_size, 8) &&
               replace_number(wav->file, WAV_RF64_SIZES + 8, data_size, 8);
    }
    return replace_number(wav->file, 4, riff_size(file_size), 4) &&
           replace_number(wav->file, wav->data_start - 4, riff_size(data_size), 4);
}

int dsdpipe_wav_close(dsdpipe_wav_file_t *wav)
{
    if (!wav->file) {
        return DSDPIPE_OK;
    }

    const bool has_sizes = write_sizes(wav);
    const int result = dsdpipe_close_written_file(wav->file);
    wav->file = NULL;
    return has_sizes ? result : DSDPIPE_ERROR_FILE_WRITE;
}
