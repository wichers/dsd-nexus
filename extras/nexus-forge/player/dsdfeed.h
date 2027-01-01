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

#ifndef PLAYER_DSDFEED_H
#define PLAYER_DSDFEED_H

#include <QByteArray>
#include <QList>

#include <atomic>

#include "audioqueue.h"
#include "streamformat.h"

/** @brief Ways in which sound devices take the samples of one channel; bytes in order of address */
enum class DsdLayout {
    Bytes,                      ///< 8 samples, the first one is the highest bit
    BytesReversed,              ///< 8 samples, the first one is the lowest bit
    Words16Le,                  ///< 16 samples; the first one is the highest bit of the word
    Words16Be,
    Words32Le,                  ///< 32 samples; the first one is the highest bit of the word
    Words32Be,
    /* DSD over PCM: 16 samples in the low bits of a 24-bit PCM sample, and a marker above them */
    Dop24,                      ///< 24-bit little endian
    Dop32,                      ///< The high 24 bits of 32, little endian
    Dop24In32,                  ///< The low 24 bits of 32, little endian
    DopFloat                    ///< 32-bit float
};

/**
 * @brief Hands the DSD of a queue to a sound device, in the layout of the device
 *
 * Never waits, and gives silence when there is nothing to play. DSD over PCM keeps its markers
 * then, because without them a device takes the rest for PCM.
 */
class DsdFeed
{
public:
    /** @param route See Channels::route() */
    DsdFeed(AudioQueue &queue, const StreamFormat &format, DsdLayout layout, const QList<int> &route);

    /** @brief Number of samples a second that a device plays in this layout */
    static int deviceRate(int dsdRate, DsdLayout layout);

    int deviceChannels() const { return static_cast<int>(m_route.size()); }
    /** @brief Bytes of one sample of the device, for one channel */
    int sampleBytes() const { return m_sampleBytes; }
    int frameBytes() const { return m_sampleBytes * deviceChannels(); }

    /** @brief Give silence, and leave the queue as it is */
    void setSuspended(bool suspended) { m_isSuspended = suspended; }

    /** @brief Fill a buffer that has the channels interleaved */
    void read(void *buffer, int frames);
    /**
     * @brief Fill a buffer for each channel
     * @param buffers Start of each channel of the device
     * @param stride Bytes between two samples of a channel
     */
    void read(uchar *const *buffers, int stride, int frames);

    /** @brief Tell the queue how much the device still has to play */
    void setDelay(qint64 frames);

private:
    AudioQueue &m_queue;
    const StreamFormat m_format;
    const DsdLayout m_layout;
    const QList<int> m_route;
    const int m_dsdBytes;           ///< DSD of one channel in one sample of the device
    const int m_sampleBytes;
    QByteArray m_dsd;
    bool m_isOddFrame = false;      ///< The markers alternate
    std::atomic<bool> m_isSuspended{false};
};

#endif // PLAYER_DSDFEED_H
