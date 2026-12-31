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

#include "gated_input.h"

#include <stdlib.h>
#include <string.h>

#include <libsautil/sa_threads.h>

#include "sacd_input.h"

typedef enum { HELD, OPEN, FAILING } gate_state_t;

struct gate_s {
    const iso_image_t *image;
    uint32_t first;
    uint32_t last;
    mtx_t mutex;
    cnd_t changed;
    gate_state_t state;
    int held_reads;
    int discs;
};

typedef struct {
    sacd_input_t base;
    gate_t *gate;
} gated_input_t;

gate_t *gate_create(const iso_image_t *image, uint32_t first, uint32_t last)
{
    gate_t *gate = calloc(1, sizeof(*gate));

    if (!gate) {
        abort();
    }
    gate->image = image;
    gate->first = first;
    gate->last = last;
    mtx_init(&gate->mutex, mtx_plain);
    cnd_init(&gate->changed);
    return gate;
}

void gate_destroy(gate_t *gate)
{
    if (gate) {
        cnd_destroy(&gate->changed);
        mtx_destroy(&gate->mutex);
        free(gate);
    }
}

static void set_state(gate_t *gate, gate_state_t state)
{
    mtx_lock(&gate->mutex);
    gate->state = state;
    cnd_broadcast(&gate->changed);
    mtx_unlock(&gate->mutex);
}

void gate_open(gate_t *gate)
{
    set_state(gate, OPEN);
}

void gate_fail(gate_t *gate)
{
    set_state(gate, FAILING);
}

void gate_wait_for_read(gate_t *gate)
{
    mtx_lock(&gate->mutex);
    while (gate->held_reads == 0) {
        cnd_wait(&gate->changed, &gate->mutex);
    }
    mtx_unlock(&gate->mutex);
}

int gate_count_discs(gate_t *gate)
{
    int count;

    mtx_lock(&gate->mutex);
    count = gate->discs;
    mtx_unlock(&gate->mutex);
    return count;
}

/* Returns whether the sectors can be read */
static bool pass(gate_t *gate)
{
    bool open;

    mtx_lock(&gate->mutex);
    gate->held_reads++;
    cnd_broadcast(&gate->changed);
    while (gate->state == HELD) {
        cnd_wait(&gate->changed, &gate->mutex);
    }
    gate->held_reads--;
    open = gate->state == OPEN;
    mtx_unlock(&gate->mutex);
    return open;
}

static int gated_read_sectors(sacd_input_t *input, uint32_t sector_pos, uint32_t sector_count,
                              uint8_t *buffer, uint32_t *sectors_read)
{
    gate_t *gate = ((gated_input_t *)input)->gate;

    if (sector_pos >= gate->image->sectors || sector_count > gate->image->sectors - sector_pos) {
        return SACD_INPUT_ERR_READ_FAILED;
    }
    if (sector_pos <= gate->last && sector_pos + sector_count > gate->first && !pass(gate)) {
        return SACD_INPUT_ERR_READ_FAILED;
    }
    memcpy(buffer, iso_sector(gate->image, sector_pos), (size_t)sector_count * ISO_SECTOR);
    *sectors_read = sector_count;
    return SACD_INPUT_OK;
}

static uint32_t gated_total_sectors(sacd_input_t *input)
{
    return ((gated_input_t *)input)->gate->image->sectors;
}

static void count_disc(gate_t *gate, int change)
{
    mtx_lock(&gate->mutex);
    gate->discs += change;
    mtx_unlock(&gate->mutex);
}

static void gated_close(sacd_input_t *input)
{
    count_disc(((gated_input_t *)input)->gate, -1);
    free(input);
}

static const sacd_input_ops_t gated_input_ops = {
    .close = gated_close,
    .read_sectors = gated_read_sectors,
    .total_sectors = gated_total_sectors,
};

sacd_t *gate_open_disc(gate_t *gate)
{
    gated_input_t *input = calloc(1, sizeof(*input));
    sacd_t *disc = sacd_create();

    if (!input || !disc) {
        abort();
    }
    input->base.ops = &gated_input_ops;
    input->gate = gate;
    count_disc(gate, 1);
    if (sacd_init_input(disc, &input->base, 1, 1) != SACD_OK) {
        abort();
    }
    return disc;
}
