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
 * @file spec_images.h
 * @brief The images of tests/sacd-spec, with their tables in the order that real discs have
 */

#ifndef TESTS_SPEC_IMAGES_H
#define TESTS_SPEC_IMAGES_H

#include <stddef.h>
#include <stdint.h>

#include "iso_builder.h"

typedef struct {
    uint8_t *file;
    size_t size;
    size_t sector_size;     /* 2048, or more with a header and trailer around the data */
    size_t header_size;
} spec_image_t;

/** Fails the test if there is no such image. Release it with free() on its file. */
void spec_image_load(spec_image_t *image, const char *name);

/**
 * Give each area TOC the order of a real disc: track times, codes, index list and texts at the
 * sectors where libsacd expects them. Leaves an area alone in which they cannot be found.
 */
void spec_image_order_tables(spec_image_t *image);

/** Copy only the 2048 data bytes of the sectors. Release the result with iso_free(). */
void spec_image_get_sectors(const spec_image_t *image, iso_image_t *sectors);

#endif /* TESTS_SPEC_IMAGES_H */
