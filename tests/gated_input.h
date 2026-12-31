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
 * @file gated_input.h
 * @brief An SACD drive that waits, or fails, when it gets to some sectors
 *
 * So a test decides how far a copy is, without waiting for a certain time.
 */

#ifndef TESTS_GATED_INPUT_H
#define TESTS_GATED_INPUT_H

#include "iso_builder.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct gate_s gate_t;

/** Holds back reads that touch the sectors first to last, until gate_open() or gate_fail() */
gate_t *gate_create(const iso_image_t *image, uint32_t first, uint32_t last);

/** All of its discs must be closed */
void gate_destroy(gate_t *gate);

void gate_open(gate_t *gate);

/** From now on, reads that touch the sectors are errors */
void gate_fail(gate_t *gate);

/** Waits until a read is held back */
void gate_wait_for_read(gate_t *gate);

/** Opens a disc behind the gate; aborts the test program if that fails */
sacd_t *gate_open_disc(gate_t *gate);

/** Number of discs that are open */
int gate_count_discs(gate_t *gate);

#ifdef __cplusplus
}
#endif

#endif /* TESTS_GATED_INPUT_H */
