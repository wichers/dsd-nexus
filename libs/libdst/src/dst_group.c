/**
 * @file dst_group.c
 * @brief Splits a group of frames between the lane and single-frame decoders
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#include "dst_group.h"
#include "dst_lanes.h"

#include <libdst/decoder.h>
#include <libsautil/mem.h>

#include <limits.h>
#include <string.h>

/** A lane pass takes about as long as this fraction of its width decoded singly */
#define LANE_PASS_COST 6

struct dst_group_s {
    int channels;
    int samples;                        /* Per channel and frame */
    size_t frame_bytes;                 /* Decoded */
    size_t input_stride;
    dst_decoder_t *single;

    /* Only with SIMD support */
    const dst_lanes_impl_t *impl;
    dst_lanes_t *lanes;
    dst_frame_t *frames;
    uint8_t *inputs;                    /* Zero-padded copies of the frames */
    uint8_t *unused_output;
};

int dst_group_size(void)
{
    const dst_lanes_impl_t *impl = dst_lanes_select();

    return impl ? impl->width : 1;
}

dst_group_t *dst_group_create(int channels, int sample_rate)
{
    dst_group_t *group = (dst_group_t *)sa_calloc(1, sizeof(*group));

    if (!group)
        return NULL;
    if (dst_decoder_init(&group->single, channels, sample_rate) != 0)
        goto fail;

    group->channels = channels;
    group->samples = 588 * (sample_rate / 44100);
    group->frame_bytes = (size_t)group->samples / 8 * channels;
    group->input_stride = group->frame_bytes + 1 + DST_INPUT_PADDING;

    group->impl = dst_lanes_select();
    if (group->impl) {
        const size_t width = group->impl->width;

        group->lanes = group->impl->create();
        group->frames = (dst_frame_t *)sa_calloc(width, sizeof(*group->frames));
        group->inputs = (uint8_t *)sa_calloc(width, group->input_stride);
        group->unused_output = (uint8_t *)sa_calloc(1, group->frame_bytes);
        if (!group->lanes || !group->frames || !group->inputs || !group->unused_output)
            goto fail;
    }
    return group;

fail:
    dst_group_destroy(group);
    return NULL;
}

void dst_group_destroy(dst_group_t *group)
{
    if (!group)
        return;
    if (group->impl)
        group->impl->destroy(group->lanes);
    sa_free(group->frames);
    sa_free(group->inputs);
    sa_free(group->unused_output);
    dst_decoder_close(group->single);
    sa_free(group);
}

/** Copy and parse a frame into slot `slot`; returns whether a lane can decode it */
static int prepare_lane(dst_group_t *group, int slot, const uint8_t *input, size_t size)
{
    dst_frame_t *frame = &group->frames[slot];
    uint8_t *data = group->inputs + slot * group->input_stride;

    /* Bit 7 clear: uncompressed frame */
    if (size < 2 || size > group->input_stride - DST_INPUT_PADDING || !(input[0] & 0x80))
        return 0;
    memcpy(data, input, size);
    memset(data + size, 0, DST_INPUT_PADDING);
    frame->data = data;
    frame->size = (int)size;
    return dst_frame_header_read(&frame->header, data, frame->size, group->channels) == 0 &&
           dst_lanes_supports(frame, group->channels, group->samples);
}

int dst_group_decode(dst_group_t *group,
                     const uint8_t *const inputs[], const size_t input_sizes[],
                     uint8_t *const outputs[], size_t output_sizes[], size_t count)
{
    const dst_frame_t *lane_frames[DST_LANES_MAX_WIDTH];
    uint8_t *lane_outputs[DST_LANES_MAX_WIDTH];
    const int width = group->impl ? group->impl->width : 0;
    int first_error = 0, used = 0, i;
    size_t f;

    memset(output_sizes, 0, count * sizeof(*output_sizes));

    if ((int)count * LANE_PASS_COST > width) {
        for (f = 0; f < count && used < width; f++) {
            if (prepare_lane(group, used, inputs[f], input_sizes[f])) {
                lane_frames[used] = &group->frames[used];
                lane_outputs[used] = outputs[f];
                output_sizes[f] = group->frame_bytes;
                used++;
            }
        }
    }
    if (used * LANE_PASS_COST > width) {
        for (i = used; i < width; i++) {
            lane_frames[i] = lane_frames[0];
            lane_outputs[i] = group->unused_output;
        }
        group->impl->decode(group->lanes, group->channels, group->samples,
                            lane_frames, lane_outputs);
    } else {
        memset(output_sizes, 0, count * sizeof(*output_sizes));
    }

    for (f = 0; f < count; f++) {
        int size = 0, error;

        if (output_sizes[f])
            continue;
        error = dst_decoder_decode(group->single, inputs[f],
                                   input_sizes[f] > INT_MAX ? INT_MAX : (int)input_sizes[f],
                                   outputs[f], &size);
        output_sizes[f] = error ? 0 : (size_t)size;
        if (error && !first_error)
            first_error = error;
    }
    return first_error;
}
