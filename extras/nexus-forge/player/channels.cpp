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

/** The place of the surround channels of a disc is at the sides, and many devices call that the back */
QList<Channels::Speaker> speakersOf(int channels)
{
    switch (channels) {
    case 1:  return {QAudioFormat::FrontCenter};
    case 2:  return {QAudioFormat::FrontLeft, QAudioFormat::FrontRight};
    case 3:  return {QAudioFormat::FrontLeft, QAudioFormat::FrontRight, QAudioFormat::FrontCenter};
    case 4:  return {QAudioFormat::FrontLeft, QAudioFormat::FrontRight, QAudioFormat::SideLeft,
                     QAudioFormat::SideRight};
    case 5:  return {QAudioFormat::FrontLeft, QAudioFormat::FrontRight, QAudioFormat::FrontCenter,
                     QAudioFormat::SideLeft, QAudioFormat::SideRight};
    case 6:  return {QAudioFormat::FrontLeft, QAudioFormat::FrontRight, QAudioFormat::FrontCenter,
                     QAudioFormat::LFE, QAudioFormat::SideLeft, QAudioFormat::SideRight};
    default: return {};
    }
}

/** Speaker that can play the channel of another one that the device does not have */
Channels::Speaker replacedBy(Channels::Speaker speaker, int channels)
{
    switch (speaker) {
    case QAudioFormat::BackLeft:   return QAudioFormat::SideLeft;
    case QAudioFormat::BackRight:  return QAudioFormat::SideRight;
    case QAudioFormat::FrontLeft:
    case QAudioFormat::FrontRight: return channels == 1 ? QAudioFormat::FrontCenter : speaker;
    default:                       return speaker;
    }
}

} // namespace

QList<int> Channels::deviceCounts(int channels)
{
    return channels <= 2 ? QList<int>{2, 6, 8} : QList<int>{6, 8};
}

QList<Channels::Speaker> Channels::usualSpeakers(int deviceChannels)
{
    const QList<Speaker> speakers{QAudioFormat::FrontLeft, QAudioFormat::FrontRight,
                                  QAudioFormat::FrontCenter, QAudioFormat::LFE,
                                  QAudioFormat::BackLeft, QAudioFormat::BackRight,
                                  QAudioFormat::SideLeft, QAudioFormat::SideRight};
    return speakers.mid(0, deviceChannels);
}

QList<int> Channels::route(int channels, const QList<Speaker> &speakers)
{
    const QList<Speaker> source = speakersOf(channels);
    QList<int> route;
    for (const Speaker speaker : speakers) {
        const Speaker replaced = replacedBy(speaker, channels);
        route << static_cast<int>(source.indexOf(speakers.contains(replaced) ? speaker : replaced));
    }
    for (int channel = 0; channel < channels; ++channel) {
        if (!route.contains(channel))
            return {};
    }
    return route;
}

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
