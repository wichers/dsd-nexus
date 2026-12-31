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

#ifndef PLAYER_PLAYER_H
#define PLAYER_PLAYER_H

#include <QAudioDevice>
#include <QList>
#include <QObject>
#include <QThread>
#include <QTimer>

#include <optional>

#include "audiooutput.h"
#include "decoder.h"

/** @brief Plays a list of tracks */
class Player : public QObject
{
    Q_OBJECT

public:
    enum class State { Stopped, Playing, Paused };

    /** @param output Has to live longer than the player */
    explicit Player(AudioOutput &output, QObject *parent = nullptr);
    ~Player() override;

    State state() const { return m_state; }
    const QList<PlaylistItem> &items() const { return m_items; }
    int index() const { return m_index; }           ///< -1 without items
    double position() const { return m_position; }  ///< In seconds
    double duration() const;

    /** @brief Format that the device gets; not valid until the sound has started */
    const StreamFormat &format() const { return m_format; }
    /** @brief The source has more channels than the device */
    bool isMixedDown() const { return m_isMixedDown; }

    /** @brief Replace the list. A player that plays or is paused goes on in the new one. */
    void setItems(const QList<PlaylistItem> &items, int index, double position);
    /** @brief Go to an item without changing the state */
    void moveTo(int index, double position = 0.0);
    void seek(double position) { moveTo(m_index, position); }
    void next() { moveTo(m_index + 1); }
    /** @brief Back to the start of the track, and from there to the one before */
    void previous();

    void play();
    void pause();
    /** @brief Stop, close the file and go back to the start of the track */
    void stop();

    /** @param volume Position of a volume control, from 0 to 1 */
    void setVolume(double volume);
    /** @param device A device that is null stands for the default one */
    void setDevice(const QAudioDevice &device);
    QList<DsdOutputInfo> dsdOutputs() const { return m_output.dsdOutputs(); }
    /** @param output Plays DSD without conversion, if it can; one that is null never does */
    void setDsdOutput(const DsdOutputInfo &output);

signals:
    void stateChanged();
    void indexChanged();
    void positionChanged();
    void formatChanged();
    void failed(int index, const QString &message);

private:
    void setState(State state);
    void setPlace(int index, double position);
    void startStream();
    void endStream();
    void startOutput();
    void update();
    void fail(int index, const QString &message);

    AudioOutput &m_output;
    QThread m_thread;
    Decoder *m_decoder;             ///< Lives in the thread, which deletes it at its end
    QTimer m_timer;

    QList<PlaylistItem> m_items;
    State m_state = State::Stopped;
    int m_index = -1;
    double m_position = 0.0;

    quint64 m_stream = 0;
    StreamFormat m_format;
    bool m_isMixedDown = false;
    bool m_isReady = false;         ///< The decoder has samples for the output
    bool m_isOutputStarted = false;
    std::optional<int> m_next;      ///< Set when all samples are queued: see Decoder::finished()
};

#endif // PLAYER_PLAYER_H
