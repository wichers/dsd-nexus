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

#ifndef PLAYER_STREAMFORMAT_H
#define PLAYER_STREAMFORMAT_H

#include <QtGlobal>

/** @brief Format of the audio between the decoder and the output */
struct StreamFormat {
    enum class Type {
        Pcm,                    ///< 32-bit float
        Dsd                     ///< One byte for each channel in turn, the first bit is the highest
    };

    Type type = Type::Pcm;
    int sampleRate = 0;         ///< Of DSD, that of the single bits
    int channels = 0;

    bool isValid() const { return sampleRate > 0 && channels > 0; }
    bool isDsd() const { return type == Type::Dsd; }

    /* A frame is the smallest part with all channels, so 8 samples of DSD */
    int frameBytes() const { return channels * (isDsd() ? 1 : 4); }
    int frameRate() const { return isDsd() ? sampleRate / 8 : sampleRate; }

    /** @brief Byte that is silent when it is repeated. In DSD, zeros are as loud as it gets. */
    char silence() const { return isDsd() ? 0x69 : 0x00; }

    bool operator==(const StreamFormat &other) const
    {
        return type == other.type && sampleRate == other.sampleRate && channels == other.channels;
    }
    bool operator!=(const StreamFormat &other) const { return !(*this == other); }
};

#endif // PLAYER_STREAMFORMAT_H
