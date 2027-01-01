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

#ifndef PLAYER_AUDIOQUEUE_H
#define PLAYER_AUDIOQUEUE_H

#include <QByteArray>
#include <QIODevice>
#include <QList>
#include <QMutex>

/**
 * @brief Samples between the decoder and the sound device
 *
 * The sound device reads it on its own thread and never waits: it gets silence when there are
 * no samples. The queue remembers what it handed out, to tell which part is audible.
 * Qt Multimedia reads it as a QIODevice, other devices use take().
 *
 * Everything belongs to a stream with a number. A new stream starts at each seek; what the
 * decoder still adds to the one before is refused.
 */
class AudioQueue : public QIODevice
{
    Q_OBJECT

public:
    struct Chunk {
        QByteArray samples;
        int frameBytes = 0;         ///< Size of one sample of all channels
        int item = -1;              ///< Index in the playlist
        double seconds = 0.0;       ///< Position in the item
        double duration = 0.0;
    };

    struct Position {
        int item = -1;              ///< -1 if nothing is audible yet
        double seconds = 0.0;
        bool ended = false;         ///< All samples were played, and finish() was called
    };

    explicit AudioQueue(QObject *parent = nullptr);

    quint64 stream() const;

    /** @brief Drop everything and start another stream, which is silent until play() */
    void restart(quint64 stream);
    /** @param silence Byte for the places without samples, from now on */
    void play(quint64 stream, char silence = 0);

    /** @return false if the stream is no longer the current one */
    bool push(quint64 stream, const Chunk &chunk);
    /** @brief No more samples follow */
    void finish(quint64 stream);
    double queuedSeconds() const;

    /** @brief Fill a buffer; what is missing is silent */
    void take(char *data, qint64 size);
    /** @param latency Bytes that were read but are not audible yet */
    void setLatency(qint64 latency);
    Position audible();

    bool isSequential() const override { return true; }
    qint64 bytesAvailable() const override;

protected:
    qint64 readData(char *data, qint64 size) override;
    qint64 writeData(const char *, qint64) override { return -1; }

private:
    /** Start of a chunk in the stream */
    struct Mark {
        qint64 offset;
        qint64 size;
        int item;
        double seconds;
        double duration;
    };

    mutable QMutex m_mutex;
    QList<Chunk> m_chunks;
    QList<Mark> m_marks;
    double m_queuedSeconds = 0.0;
    qint64 m_chunkOffset = 0;       ///< Bytes read of the first chunk
    qint64 m_offset = 0;            ///< Bytes read of the stream, with silence
    qint64 m_endOffset = -1;
    qint64 m_latency = 0;
    char m_silence = 0;
    quint64 m_stream = 0;
    bool m_isPlaying = false;
    bool m_isFinished = false;
};

#endif // PLAYER_AUDIOQUEUE_H
