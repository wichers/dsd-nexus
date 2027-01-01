/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Sector sources: image files, PS3 drives and network daemons.
 * Every backend embeds sacd_input_t as its first member and delivers plain
 * 2048-byte sectors, whatever the source stores around them.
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

#ifndef LIBSACD_SACD_INPUT_H
#define LIBSACD_SACD_INPUT_H

#include <stdbool.h>
#include <stdint.h>

#include <libsacd/sacd.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SACD_LSN_SIZE 2048

typedef enum sacd_input_error {
    SACD_INPUT_OK                =  0,
    SACD_INPUT_ERR_INVALID_ARG   = -1,
    SACD_INPUT_ERR_OUT_OF_MEMORY = -2,
    SACD_INPUT_ERR_OPEN_FAILED   = -3,
    SACD_INPUT_ERR_READ_FAILED   = -4,
    SACD_INPUT_ERR_AUTH_FAILED   = -5,
    SACD_INPUT_ERR_NOT_SUPPORTED = -6,
    SACD_INPUT_ERR_NETWORK       = -7,
    SACD_INPUT_ERR_LOST          = -8,  /**< The source is gone, so other sectors fail too */
    SACD_INPUT_ERR_INTERRUPTED   = -9   /**< The function of sacd_input_set_interrupt() ended the wait */
} sacd_input_error_t;

typedef struct sacd_input_s sacd_input_t;

typedef struct sacd_input_ops {
    void (*close)(sacd_input_t *self);

    /** See sacd_input_read_sectors(); the arguments are already checked. */
    int (*read_sectors)(sacd_input_t *self, uint32_t sector_pos, uint32_t sector_count,
                        uint8_t *buffer, uint32_t *sectors_read);

    uint32_t (*total_sectors)(sacd_input_t *self);

    /** Optional: unlock the source before the first read. */
    int (*authenticate)(sacd_input_t *self);

    /** Optional: decrypt sectors of a DST coded track area in place. */
    int (*decrypt)(sacd_input_t *self, uint8_t *buffer, uint32_t sector_count);
} sacd_input_ops_t;

struct sacd_input_s {
    const sacd_input_ops_t *ops;

    /** Set by sacd_input_set_interrupt(), or NULL; for sources that can wait for long. */
    bool (*interrupted)(void *arg);
    void *interrupt_arg;
};

/**
 * @brief Open a source by path.
 *
 * "host:port" is a network daemon, "/dev/..." or a bare Windows drive is a
 * PS3 drive, anything else is an image file.
 *
 * @param[out] out  The source, or NULL on failure
 * @return SACD_INPUT_OK or a negative sacd_input_error_t; the reason is logged
 */
int sacd_input_open(const char *path, sacd_input_t **out);

int sacd_input_open_file(const char *path, sacd_input_t **out);
#ifndef SACD_NO_PS3DRIVE
int sacd_input_open_network(const char *host, uint16_t port, sacd_input_t **out);
int sacd_input_open_device(const char *device, sacd_input_t **out);
#endif

/** @return Number of sectors, or 0 if the source does not know */
uint32_t sacd_input_total_sectors(sacd_input_t *input);

/** @return SACD_INPUT_OK also for sources that need no authentication */
int sacd_input_authenticate(sacd_input_t *input);

/** @return Whether the track areas with DST audio are encrypted until sacd_input_decrypt() */
bool sacd_input_is_encrypted(const sacd_input_t *input);

/** @brief Decrypt sectors in place; does nothing for plain sources. */
int sacd_input_decrypt(sacd_input_t *input, uint8_t *buffer, uint32_t sector_count);

/**
 * @brief Read consecutive sectors.
 *
 * @param[out] buffer        Room for sector_count * SACD_LSN_SIZE bytes
 * @param[out] sectors_read  Complete sectors at the start of the buffer, also on failure
 * @return SACD_INPUT_OK only if every sector was read
 */
int sacd_input_read_sectors(sacd_input_t *input, uint32_t sector_pos, uint32_t sector_count,
                            uint8_t *buffer, uint32_t *sectors_read);

#ifdef __cplusplus
}
#endif

#endif /* LIBSACD_SACD_INPUT_H */
