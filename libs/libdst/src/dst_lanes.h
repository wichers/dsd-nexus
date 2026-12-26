/**
 * @file dst_lanes.h
 * @brief Lockstep SIMD decoder for groups of independent DST frames
 *
 * A DST frame is strictly serial, but frames do not depend on each other. This
 * decoder runs one frame per SIMD lane, so it only pays off for groups.
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#ifndef DST_LANES_H
#define DST_LANES_H

#include <stdint.h>
#include "frame_header.h"

#define DST_LANES_MAX_WIDTH 32

typedef struct dst_lanes_s dst_lanes_t;

/** A compressed frame with its parsed header. */
typedef struct dst_frame_s {
    dst_frame_header_t header;
    const uint8_t *data;                /**< Followed by DST_INPUT_PADDING zero bytes */
    int size;
} dst_frame_t;

/** One compiled instruction-set variant. */
typedef struct dst_lanes_impl_s {
    int width;                          /**< Frames decoded per call */
    dst_lanes_t *(*create)(void);
    void (*destroy)(dst_lanes_t *lanes);
    /** Decodes exactly `width` frames; every frame must be dst_lanes_supports(). */
    void (*decode)(dst_lanes_t *lanes, int channels, int samples,
                   const dst_frame_t *const frames[], uint8_t *const outputs[]);
} dst_lanes_impl_t;

/** Best variant for the running CPU, or NULL if it has none. */
const dst_lanes_impl_t *dst_lanes_select(void);

/** Whether the lane arithmetic can represent this frame exactly. */
int dst_lanes_supports(const dst_frame_t *frame, int channels, int samples);

#endif /* DST_LANES_H */
