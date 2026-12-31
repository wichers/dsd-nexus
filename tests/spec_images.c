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

#include "spec_images.h"

#include "dsdpipe_fixtures.h"
#include "sacd_specification.h"

#include <libsautil/bswap.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <setjmp.h>
#include <cmocka.h>

#define MAX_TOC_SECTORS 128
#define TEXT_SECTOR 5

static uint8_t *sector_data(const spec_image_t *image, uint32_t lsn)
{
    return image->file + lsn * image->sector_size + image->header_size;
}

static uint32_t sector_count(const spec_image_t *image)
{
    return (uint32_t)(image->size / image->sector_size);
}

void spec_image_load(spec_image_t *image, const char *name)
{
    static const struct {
        size_t sector;
        size_t header;
    } layouts[] = {{2048, 0}, {2064, 12}, {2054, 6}, {2054, 4}, {2054, 0}};
    char path[1024];

    snprintf(path, sizeof(path), "%s/%s", SPEC_IMAGES_DIR, name);
    image->file = read_file(path, &image->size);
    for (size_t i = 0; i < sizeof(layouts) / sizeof(layouts[0]); i++) {
        const size_t master_toc = ISO_MASTER_TOC_LSN * layouts[i].sector + layouts[i].header;

        if (master_toc + ISO_SECTOR <= image->size &&
            memcmp(image->file + master_toc, "SACDMTOC", 8) == 0) {
            image->sector_size = layouts[i].sector;
            image->header_size = layouts[i].header;
            return;
        }
    }
    image->sector_size = ISO_SECTOR;
    image->header_size = 0;
}

static void order_area(spec_image_t *image, uint32_t start, uint32_t length)
{
    static const struct {
        const char *id;
        uint32_t sectors;
    } tables[] = {{"SACDTRL1", 1}, {"SACDTRL2", 1}, {"SACD_IGL", 2}, {"SACDTTxt", 1},
                  {"SACD_ACC", 32}};
    enum { TABLE_COUNT = sizeof(tables) / sizeof(tables[0]), TEXTS = 3, ACCESS_LIST = 4 };
    uint32_t position[TABLE_COUNT] = {0};
    bool is_placed[MAX_TOC_SECTORS] = {true};
    uint32_t next = 1;
    uint8_t *copy;
    area_data_t *area;

    if (start == 0 || length == 0 || length > MAX_TOC_SECTORS ||
        start > sector_count(image) || length > sector_count(image) - start ||
        (memcmp(sector_data(image, start), "TWOCHTOC", 8) != 0 &&
         memcmp(sector_data(image, start), "MULCHTOC", 8) != 0)) {
        return;
    }

    for (uint32_t i = 1, sectors; i < length; i += sectors) {
        sectors = 0;
        for (int table = 0; table < TABLE_COUNT; table++) {
            if (memcmp(sector_data(image, start + i), tables[table].id, 8) == 0) {
                sectors = tables[table].sectors;
                if (position[table] == 0 && sectors <= length - i) {
                    position[table] = i;
                }
            }
        }
        if (sectors == 0) {
            break;
        }
    }
    if (!position[0] || !position[1] || !position[2]) {
        return;
    }

    copy = malloc((size_t)length * ISO_SECTOR);
    assert_non_null(copy);
    for (uint32_t i = 0; i < length; i++) {
        memcpy(copy + i * ISO_SECTOR, sector_data(image, start + i), ISO_SECTOR);
    }
    for (int table = 0; table < ACCESS_LIST; table++) {
        for (uint32_t i = 0; position[table] && i < tables[table].sectors; i++) {
            memcpy(sector_data(image, start + next++), copy + (position[table] + i) * ISO_SECTOR,
                   ISO_SECTOR);
            is_placed[position[table] + i] = true;
        }
    }
    for (uint32_t i = 0; i < length; i++) {
        if (!is_placed[i]) {
            memcpy(sector_data(image, start + next++), copy + i * ISO_SECTOR, ISO_SECTOR);
        }
    }
    free(copy);

    area = (area_data_t *)sector_data(image, start);
    area->track_text_ptr = position[TEXTS] ? sa_be2ne16(TEXT_SECTOR) : 0;
    area->index_list_ptr = 0;
    area->access_list_ptr = 0;
    area->track_weblink_list_ptr = 0;
}

void spec_image_order_tables(spec_image_t *image)
{
    master_toc_0_t toc;

    if (sector_count(image) <= ISO_MASTER_TOC_LSN) {
        return;
    }
    memcpy(&toc, sector_data(image, ISO_MASTER_TOC_LSN), sizeof(toc));
    order_area(image, sa_be2ne32(toc.disc.stereo_toc_1_lsn), sa_be2ne16(toc.disc.stereo_toc_length));
    order_area(image, sa_be2ne32(toc.disc.stereo_toc_2_lsn), sa_be2ne16(toc.disc.stereo_toc_length));
    order_area(image, sa_be2ne32(toc.disc.mc_toc_1_lsn), sa_be2ne16(toc.disc.mc_toc_length));
    order_area(image, sa_be2ne32(toc.disc.mc_toc_2_lsn), sa_be2ne16(toc.disc.mc_toc_length));
}

void spec_image_get_sectors(const spec_image_t *image, iso_image_t *sectors)
{
    memset(sectors, 0, sizeof(*sectors));
    sectors->sectors = sector_count(image);
    sectors->data = malloc((size_t)sectors->sectors * ISO_SECTOR);
    assert_non_null(sectors->data);
    for (uint32_t i = 0; i < sectors->sectors; i++) {
        memcpy(iso_sector(sectors, i), sector_data(image, i), ISO_SECTOR);
    }
}
