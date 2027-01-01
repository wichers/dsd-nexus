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

#include "dsdfeed.h"

#include <array>
#include <cstring>

namespace {

constexpr uchar MARKERS[2] = {0x05, 0xFA};

int dsdBytesOf(DsdLayout layout)
{
    switch (layout) {
    case DsdLayout::Bytes:
    case DsdLayout::BytesReversed:
        return 1;
    case DsdLayout::Words32Le:
    case DsdLayout::Words32Be:
        return 4;
    default:
        return 2;
    }
}

int sampleBytesOf(DsdLayout layout)
{
    switch (layout) {
    case DsdLayout::Dop24:
        return 3;
    case DsdLayout::Dop32:
    case DsdLayout::Dop24In32:
    case DsdLayout::DopFloat:
        return 4;
    default:
        return dsdBytesOf(layout);
    }
}

uchar reversed(uchar byte)
{
    byte = static_cast<uchar>((byte & 0xF0) >> 4 | (byte & 0x0F) << 4);
    byte = static_cast<uchar>((byte & 0xCC) >> 2 | (byte & 0x33) << 2);
    return static_cast<uchar>((byte & 0xAA) >> 1 | (byte & 0x55) << 1);
}

/** @param in The bytes of one channel, in the order in which they are heard */
void pack(DsdLayout layout, const uchar *in, uchar marker, uchar *out)
{
    switch (layout) {
    case DsdLayout::Bytes:
        out[0] = in[0];
        break;
    case DsdLayout::BytesReversed:
        out[0] = reversed(in[0]);
        break;
    case DsdLayout::Words16Be:
    case DsdLayout::Words32Be:
        std::memcpy(out, in, static_cast<size_t>(dsdBytesOf(layout)));
        break;
    case DsdLayout::Words16Le:
        out[0] = in[1];
        out[1] = in[0];
        break;
    case DsdLayout::Words32Le:
        out[0] = in[3];
        out[1] = in[2];
        out[2] = in[1];
        out[3] = in[0];
        break;
    case DsdLayout::Dop24:
        out[0] = in[1];
        out[1] = in[0];
        out[2] = marker;
        break;
    case DsdLayout::Dop32:
        out[0] = 0;
        out[1] = in[1];
        out[2] = in[0];
        out[3] = marker;
        break;
    case DsdLayout::Dop24In32:
        out[0] = in[1];
        out[1] = in[0];
        out[2] = marker;
        out[3] = (marker & 0x80) ? 0xFF : 0x00;
        break;
    case DsdLayout::DopFloat: {
        /* A float holds all 24-bit numbers exactly */
        const int value = static_cast<qint8>(marker) * 65536 + in[0] * 256 + in[1];
        const float sample = static_cast<float>(value) / 8388608.0f;
        std::memcpy(out, &sample, sizeof(sample));
        break;
    }
    }
}

} // namespace

DsdFeed::DsdFeed(AudioQueue &queue, const StreamFormat &format, DsdLayout layout,
                 const QList<int> &route)
    : m_queue(queue)
    , m_format(format)
    , m_layout(layout)
    , m_route(route)
    , m_dsdBytes(dsdBytesOf(layout))
    , m_sampleBytes(sampleBytesOf(layout))
{
}

int DsdFeed::deviceRate(int dsdRate, DsdLayout layout)
{
    return dsdRate / 8 / dsdBytesOf(layout);
}

void DsdFeed::read(void *buffer, int frames)
{
    std::array<uchar *, 32> buffers;
    Q_ASSERT(deviceChannels() <= static_cast<int>(buffers.size()));
    for (int i = 0; i < deviceChannels(); ++i)
        buffers[static_cast<size_t>(i)] = static_cast<uchar *>(buffer) + i * m_sampleBytes;
    read(buffers.data(), frameBytes(), frames);
}

void DsdFeed::read(uchar *const *buffers, int stride, int frames)
{
    const int channels = m_format.channels;
    m_dsd.resize(static_cast<qsizetype>(frames) * m_dsdBytes * channels);
    if (m_isSuspended)
        m_dsd.fill(m_format.silence());
    else
        m_queue.take(m_dsd.data(), m_dsd.size());

    const auto *dsd = reinterpret_cast<const uchar *>(m_dsd.constData());
    for (int i = 0; i < deviceChannels(); ++i) {
        const int channel = m_route.at(i);
        const uchar *in = dsd + channel;
        uchar *out = buffers[i];
        std::array<uchar, 4> bytes;
        bytes.fill(static_cast<uchar>(m_format.silence()));
        for (int frame = 0; frame < frames; ++frame) {
            for (int j = 0; channel >= 0 && j < m_dsdBytes; ++j) {
                bytes[static_cast<size_t>(j)] = *in;
                in += channels;
            }
            pack(m_layout, bytes.data(), MARKERS[(m_isOddFrame ? 1 : 0) ^ (frame & 1)], out);
            out += stride;
        }
    }
    m_isOddFrame ^= (frames & 1) != 0;
}

void DsdFeed::setDelay(qint64 frames)
{
    m_queue.setLatency(qMax<qint64>(0, frames) * m_dsdBytes * m_format.channels);
}
