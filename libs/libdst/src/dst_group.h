/**
 * @file dst_group.h
 * @brief Decode a group of independent DST frames on one thread
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#ifndef DST_GROUP_H
#define DST_GROUP_H

#include <stddef.h>
#include <stdint.h>

typedef struct dst_group_s dst_group_t;

/** Number of frames that are decoded most efficiently together. */
int dst_group_size(void);

/** @return Decoder for groups of up to dst_group_size() frames, or NULL */
dst_group_t *dst_group_create(int channels, int sample_rate);
void dst_group_destroy(dst_group_t *group);

/**
 * Decode `count` frames. Frames fail independently: a frame that cannot be
 * decoded gets output size 0.
 *
 * @return 0, or the error of the first frame that failed
 */
int dst_group_decode(dst_group_t *group,
                     const uint8_t *const inputs[], const size_t input_sizes[],
                     uint8_t *const outputs[], size_t output_sizes[], size_t count);

#endif /* DST_GROUP_H */
