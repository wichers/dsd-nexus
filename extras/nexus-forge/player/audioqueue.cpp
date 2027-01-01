/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 * Copyright (c) 2020, 2026 Val Doroshchuk <valbok@gmail.com>
 *
 * Based on QtAVPlayer, whose licence is in LICENSE.QtAVPlayer.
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

#include "audioqueue.h"

#include <cstring>
#include <limits>

AudioQueue::AudioQueue(QObject *parent)
    : QIODevice(parent)
{
    open(QIODevice::ReadOnly | QIODevice::Unbuffered);
}

quint64 AudioQueue::stream() const
{
    QMutexLocker locker(&m_mutex);
    return m_stream;
}

void AudioQueue::restart(quint64 stream)
{
    QMutexLocker locker(&m_mutex);
    m_chunks.clear();
    m_marks.clear();
    m_queuedSeconds = 0.0;
    m_chunkOffset = 0;
    m_offset = 0;
    m_endOffset = -1;
    m_stream = stream;
    m_isPlaying = false;
    m_isFinished = false;
}

void AudioQueue::play(quint64 stream, char silence)
{
    QMutexLocker locker(&m_mutex);
    m_silence = silence;
    if (stream == m_stream)
        m_isPlaying = true;
}

bool AudioQueue::push(quint64 stream, const Chunk &chunk)
{
    QMutexLocker locker(&m_mutex);
    if (stream != m_stream)
        return false;
    if (!chunk.samples.isEmpty()) {
        m_chunks << chunk;
        m_queuedSeconds += chunk.duration;
    }
    return true;
}

void AudioQueue::finish(quint64 stream)
{
    QMutexLocker locker(&m_mutex);
    if (stream == m_stream)
        m_isFinished = true;
}

double AudioQueue::queuedSeconds() const
{
    QMutexLocker locker(&m_mutex);
    return m_queuedSeconds;
}

void AudioQueue::setLatency(qint64 latency)
{
    QMutexLocker locker(&m_mutex);
    m_latency = latency;
}

AudioQueue::Position AudioQueue::audible()
{
    QMutexLocker locker(&m_mutex);
    const qint64 offset = m_offset - m_latency;
    while (m_marks.size() > 1 && m_marks.at(1).offset <= offset)
        m_marks.removeFirst();

    Position position;
    position.ended = (m_endOffset >= 0 && offset >= m_endOffset);
    if (!m_marks.isEmpty() && m_marks.first().offset <= offset) {
        const Mark &mark = m_marks.first();
        const double part = static_cast<double>(offset - mark.offset) / static_cast<double>(mark.size);
        position.item = mark.item;
        position.seconds = mark.seconds + mark.duration * qMin(1.0, part);
    }
    return position;
}

qint64 AudioQueue::bytesAvailable() const
{
    /* Sound devices do not ask for more than an empty device has */
    return std::numeric_limits<int>::max();
}

qint64 AudioQueue::readData(char *data, qint64 size)
{
    take(data, size);
    return size;
}

void AudioQueue::take(char *data, qint64 size)
{
    QMutexLocker locker(&m_mutex);
    if (!m_isPlaying) {
        memset(data, m_silence, static_cast<size_t>(size));
        return;
    }

    qint64 done = 0;
    while (done < size) {
        qint64 count = size - done;
        if (m_chunks.isEmpty()) {
            if (m_isFinished && m_endOffset < 0)
                m_endOffset = m_offset;
            memset(data + done, m_silence, static_cast<size_t>(count));
        } else if (m_chunkOffset == 0 && m_offset % m_chunks.first().frameBytes != 0) {
            /* Silence can end inside a sample; the channels would change places */
            const int frameBytes = m_chunks.first().frameBytes;
            count = qMin(count, frameBytes - m_offset % frameBytes);
            memset(data + done, m_silence, static_cast<size_t>(count));
        } else {
            const Chunk &chunk = m_chunks.first();
            if (m_chunkOffset == 0) {
                m_marks << Mark{m_offset, chunk.samples.size(), chunk.item, chunk.seconds,
                                chunk.duration};
            }
            count = qMin(count, chunk.samples.size() - m_chunkOffset);
            memcpy(data + done, chunk.samples.constData() + m_chunkOffset, static_cast<size_t>(count));
            m_chunkOffset += count;
            if (m_chunkOffset == chunk.samples.size()) {
                m_queuedSeconds -= chunk.duration;
                m_chunks.removeFirst();
                m_chunkOffset = 0;
            }
        }
        done += count;
        m_offset += count;
    }
}
