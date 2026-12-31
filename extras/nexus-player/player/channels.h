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

#ifndef PLAYER_CHANNELS_H
#define PLAYER_CHANNELS_H

#include <QAudioFormat>
#include <QList>

#include <cstddef>

/** @brief Speakers of the channels in DSD audio */
namespace Channels {

/** @brief Speakers in the order of the samples, or unknown for a number that has no fixed ones */
QAudioFormat::ChannelConfig config(int channels);

using Speaker = QAudioFormat::AudioChannelPosition;

/** @brief Numbers of channels in which a device can play so many of the source, best one first */
QList<int> deviceCounts(int channels);

/** @brief Speakers of a device that does not tell which ones it has */
QList<Speaker> usualSpeakers(int deviceChannels);

/**
 * @brief Connect the channels of a source with the speakers of a device
 * @return For each speaker, the number of its channel or -1 for silence. Empty if a channel has no
 *         speaker.
 */
QList<int> route(int channels, const QList<Speaker> &speakers);

/**
 * @brief Mix all channels but the bass effects into two
 *
 * The result has the same full scale as the source, so that loud passages are not cut off.
 *
 * @param frames Number of samples for each channel
 * @param out Receives 2 * frames samples
 */
void mixToStereo(const float *in, int channels, size_t frames, float *out);

} // namespace Channels

#endif // PLAYER_CHANNELS_H
