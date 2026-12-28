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

/**
 * @file test_sacd_drive.c
 * @brief Reading from a drive that encrypts the audio and cannot read some sectors
 *
 * The fake drive takes the place of the image file input of the library.
 */

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <setjmp.h>
#include <cmocka.h>

#include <stdlib.h>
#include <string.h>

#include <libsacd/sacd.h>

#include "iso_builder.h"
#include "sacd_input.h"

#define KEY 0xA5

static iso_disc_t s_disc;
static iso_image_t s_image;
#define NO_SECTOR UINT32_MAX

static uint32_t s_bad_sectors[2];

/* ---- Fake drive ---- */

static void drive_close(sacd_input_t *input)
{
    (void)input;
}

static uint32_t drive_total_sectors(sacd_input_t *input)
{
    (void)input;
    return s_image.sectors;
}

static bool is_encrypted(uint32_t lsn)
{
    return (lsn >= s_image.stereo.audio_start && lsn <= s_image.stereo.audio_end) ||
           (lsn >= s_image.multichannel.audio_start && lsn <= s_image.multichannel.audio_end);
}

static int drive_decrypt(sacd_input_t *input, uint8_t *buffer, uint32_t sector_count)
{
    (void)input;
    for (size_t i = 0; i < (size_t)sector_count * ISO_SECTOR; i++) {
        buffer[i] ^= KEY;
    }
    return SACD_INPUT_OK;
}

static int drive_read_sectors(sacd_input_t *input, uint32_t sector_pos, uint32_t sector_count,
                              uint8_t *buffer, uint32_t *sectors_read)
{
    for (uint32_t i = 0; i < sector_count; i++) {
        const uint32_t lsn = sector_pos + i;

        if (lsn >= s_image.sectors || lsn == s_bad_sectors[0] || lsn == s_bad_sectors[1]) {
            return SACD_INPUT_ERR_READ_FAILED;
        }
        memcpy(buffer + (size_t)i * ISO_SECTOR, iso_sector(&s_image, lsn), ISO_SECTOR);
        if (is_encrypted(lsn)) {
            drive_decrypt(input, buffer + (size_t)i * ISO_SECTOR, 1);
        }
        *sectors_read = i + 1;
    }
    return SACD_INPUT_OK;
}

int sacd_input_open_file(const char *path, sacd_input_t **out)
{
    static const sacd_input_ops_t ops = {
        .close = drive_close,
        .read_sectors = drive_read_sectors,
        .total_sectors = drive_total_sectors,
        .decrypt = drive_decrypt,
    };
    static sacd_input_t drive = {.ops = &ops};

    (void)path;
    *out = &drive;
    return SACD_INPUT_OK;
}

/* ---- Tests ---- */

static int insert_disc(void **state)
{
    sacd_t *ctx = sacd_create();

    iso_default_disc(&s_disc, FRAME_FORMAT_DST);
    s_disc.multichannel = s_disc.stereo;
    s_disc.multichannel.channels = 5;
    s_disc.multichannel.opaque = &s_disc.multichannel;
    iso_build(&s_disc, &s_image);
    s_bad_sectors[0] = s_bad_sectors[1] = NO_SECTOR;
    *state = ctx;
    return ctx ? 0 : -1;
}

static int remove_disc(void **state)
{
    sacd_destroy(*state);
    iso_free(&s_image);
    return 0;
}

static int open_drive(sacd_t *ctx)
{
    return sacd_init(ctx, "drive", 1, 1);
}

static void assert_raw_sectors(sacd_t *ctx, uint32_t first, uint32_t end)
{
    uint8_t *data = malloc((size_t)(end - first) * ISO_SECTOR);
    uint32_t sectors_read = 0;

    assert_non_null(data);
    assert_int_equal(sacd_read_raw_sectors(ctx, first, end - first, data, &sectors_read), SACD_OK);
    assert_int_equal(sectors_read, end - first);
    assert_memory_equal(data, iso_sector(&s_image, first), (size_t)(end - first) * ISO_SECTOR);
    free(data);
}

static void test_raw_sectors_are_decrypted(void **state)
{
    assert_int_equal(open_drive(*state), SACD_OK);
    assert_raw_sectors(*state, 0, s_image.sectors);
}

static void test_one_unreadable_toc_copy(void **state)
{
    channel_t types[2];
    uint16_t type_count = 2;

    s_bad_sectors[0] = s_image.multichannel.toc[0] + 1;
    s_bad_sectors[1] = s_image.stereo.toc[1];
    assert_int_equal(open_drive(*state), SACD_OK);
    assert_int_equal(sacd_get_available_channel_types(*state, types, &type_count), SACD_OK);
    assert_int_equal(type_count, 2);
}

static void test_unreadable_area_is_an_error(void **state)
{
    s_bad_sectors[0] = s_image.multichannel.toc[0];
    s_bad_sectors[1] = s_image.multichannel.toc[1];
    assert_int_equal(open_drive(*state), SACD_IO_ERROR);

    /* The copy that cannot be read may be a good one */
    s_bad_sectors[0] = NO_SECTOR;
    memset(iso_sector(&s_image, s_image.multichannel.toc[0]), 0, ISO_SECTOR);
    assert_int_equal(open_drive(*state), SACD_IO_ERROR);

    s_bad_sectors[1] = NO_SECTOR;
    assert_int_equal(open_drive(*state), SACD_OK);
}

static void test_area_behind_the_end_is_left_out(void **state)
{
    const bool stereo_first = s_image.stereo.toc[0] < s_image.multichannel.toc[0];
    channel_t type;
    uint16_t type_count = 1;

    s_image.sectors = stereo_first ? s_image.multichannel.toc[0] : s_image.stereo.toc[0];
    assert_int_equal(open_drive(*state), SACD_OK);
    assert_int_equal(sacd_get_available_channel_types(*state, &type, &type_count), SACD_OK);
    assert_int_equal(type, stereo_first ? TWO_CHANNEL : MULTI_CHANNEL);
}

static void test_encrypted_sectors_are_not_returned(void **state)
{
    const iso_area_layout_t *area = &s_image.multichannel;
    uint8_t data[2 * ISO_SECTOR];
    uint32_t sectors_read = 1;

    memset(iso_sector(&s_image, area->toc[0]), 0, ISO_SECTOR);
    memset(iso_sector(&s_image, area->toc[1]), 0, ISO_SECTOR);
    assert_int_equal(open_drive(*state), SACD_OK);

    assert_int_equal(sacd_read_raw_sectors(*state, area->audio_start - 1, 2, data, &sectors_read),
                     SACD_IO_ERROR);
    assert_int_equal(sectors_read, 0);
    assert_int_equal(sacd_read_raw_sectors(*state, area->audio_end, 1, data, &sectors_read),
                     SACD_IO_ERROR);

    /* Everything else can still be read */
    assert_raw_sectors(*state, area->toc[0], area->toc[0] + 1);
    assert_raw_sectors(*state, area->toc[1], area->toc[1] + 1);
    assert_raw_sectors(*state, s_image.stereo.toc[0], s_image.stereo.toc[1]);
}

#define TEST(name) cmocka_unit_test_setup_teardown(name, insert_disc, remove_disc)

int main(void)
{
    const struct CMUnitTest tests[] = {
        TEST(test_raw_sectors_are_decrypted),
        TEST(test_one_unreadable_toc_copy),
        TEST(test_unreadable_area_is_an_error),
        TEST(test_area_behind_the_end_is_left_out),
        TEST(test_encrypted_sectors_are_not_returned),
    };

    return cmocka_run_group_tests(tests, NULL, NULL);
}
