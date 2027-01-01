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

#ifndef PLAYER_DECODER_H
#define PLAYER_DECODER_H

#include <QList>
#include <QMutex>
#include <QObject>
#include <QString>
#include <QTimer>

#include "audiooutput.h"
#include "source.h"

struct PlaylistItem {
    QString path;
    dsdpipe_channel_type_t area = DSDPIPE_CHANNEL_STEREO;
    int track = 0;                  ///< Position in the file, from 1
    double seconds = 0.0;
    quint32 frames = 0;             ///< Whole frames of 1/75 second
    Source::Opener open;            ///< For a source that is not a file; path is then only its name
};

/**
 * @brief Fills the queue of an output with the items of a playlist
 *
 * Audio is passed on as DSD if the output can play that, and converted to PCM otherwise.
 * Runs on a thread of its own. Items with the same output format follow each other without a gap.
 */
class Decoder : public QObject
{
    Q_OBJECT

public:
    struct Request {
        quint64 stream = 0;
        QList<PlaylistItem> items;
        int index = 0;
        double seconds = 0.0;       ///< Start in the first item
        OutputCapabilities output;
    };

    explicit Decoder(AudioQueue &queue);

    /** @brief Start a stream. Does nothing if the queue has already gone on to another one. */
    void start(const Request &request);
    /** @brief Close the file, and forget the playlist */
    void close();
    /**
     * @brief End a read that waits for its data, such as that of a disc that is being copied
     *
     * Can be called on any thread. Move the queue on to another stream first.
     */
    void interrupt();

signals:
    /** @brief The queue holds enough to start the output */
    void ready(quint64 stream, const StreamFormat &format, bool isMixedDown);
    /**
     * @brief No more samples follow
     * @param next Item that needs a stream of its own because of its format, or -1 at the end
     */
    void finished(quint64 stream, int next);
    void failed(quint64 stream, int item, const QString &message);

private:
    bool openItem(int index, QString *error);
    void setPipe(Source::Pipe pipe);
    void closePipe();
    /** @brief Find a format that both the file and the device have */
    bool startPipe(QString *error);
    int startPcm(dsdpipe_format_t *format);
    bool seek(int index, double seconds, QString *error);
    void step();
    void goToNextItem();
    void setReady();

    AudioQueue &m_queue;
    QTimer m_timer;
    Request m_request;
    int m_index = 0;

    QMutex m_pipeMutex;                 ///< Guards m_pipe against interrupt()
    std::shared_ptr<void> m_owner;      ///< Of the source in m_pipe, see Source::Opener
    Source::Pipe m_pipe;
    QString m_path;
    dsdpipe_channel_type_t m_area = DSDPIPE_CHANNEL_STEREO;
    StreamFormat m_source;              ///< Samples from the pipe
    StreamFormat m_format;              ///< Samples for the queue
    OutputCapabilities m_output;        ///< For which m_format was chosen

    double m_start = 0.0;               ///< Position of the last seek
    qint64 m_frames = 0;                ///< Read since then
    bool m_isReady = false;
};

#endif // PLAYER_DECODER_H
