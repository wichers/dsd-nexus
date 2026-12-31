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

#include "channels.h"

#include <algorithm>
#include <array>

namespace {

constexpr int MAX_CHANNELS = 6;
constexpr float SHARED = 0.70710678f;   /* A centre or surround channel, as in ITU-R BS.775 */

struct Gains {
    std::array<float, MAX_CHANNELS> left;
    std::array<float, MAX_CHANNELS> right;
};

Gains gainsOf(int channels)
{
    switch (channels) {
    case 1:  return {{1}, {1}};
    case 3:  return {{1, 0, SHARED}, {0, 1, SHARED}};
    case 4:  return {{1, 0, SHARED, 0}, {0, 1, 0, SHARED}};
    case 5:  return {{1, 0, SHARED, SHARED, 0}, {0, 1, SHARED, 0, SHARED}};
    case 6:  return {{1, 0, SHARED, 0, SHARED, 0}, {0, 1, SHARED, 0, 0, SHARED}};
    default: return {{1, 0}, {0, 1}};
    }
}

} // namespace

QAudioFormat::ChannelConfig Channels::config(int channels)
{
    switch (channels) {
    case 2:  return QAudioFormat::ChannelConfigStereo;
    case 3:  return QAudioFormat::ChannelConfig3Dot0;
    case 5:  return QAudioFormat::ChannelConfigSurround5Dot0;
    case 6:  return QAudioFormat::ChannelConfigSurround5Dot1;
    default: return QAudioFormat::ChannelConfigUnknown;
    }
}

void Channels::mixToStereo(const float *in, int channels, size_t frames, float *out)
{
    const Gains gains = gainsOf(channels);
    const int used = std::min(channels, MAX_CHANNELS);
    float total = 0.0f;
    for (const float gain : gains.left)
        total += gain;

    for (size_t i = 0; i < frames; ++i) {
        float left = 0.0f;
        float right = 0.0f;
        for (int channel = 0; channel < used; ++channel) {
            left += in[channel] * gains.left[channel];
            right += in[channel] * gains.right[channel];
        }
        out[2 * i] = left / total;
        out[2 * i + 1] = right / total;
        in += channels;
    }
}
