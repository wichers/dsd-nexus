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

#include "player.h"

#include <QAudio>

namespace {

constexpr int UPDATE_MS = 100;
constexpr double RESTART_SECONDS = 3.0;     /* Later than this, previous() restarts the track */

} // namespace

Player::Player(AudioOutput &output, QObject *parent)
    : QObject(parent)
    , m_output(output)
    , m_decoder(new Decoder(output.queue()))
{
    m_decoder->moveToThread(&m_thread);
    connect(&m_thread, &QThread::finished, m_decoder, &QObject::deleteLater);

    connect(m_decoder, &Decoder::ready, this,
            [this](quint64 stream, const StreamFormat &format, bool isMixedDown) {
        if (stream != m_stream)
            return;
        m_format = format;
        m_isMixedDown = isMixedDown;
        m_isReady = true;
        emit formatChanged();
        if (m_state == State::Playing)
            startOutput();
    });
    connect(m_decoder, &Decoder::finished, this, [this](quint64 stream, int next) {
        if (stream == m_stream)
            m_next = next;
    });
    connect(m_decoder, &Decoder::failed, this, [this](quint64 stream, int index, const QString &message) {
        if (stream == m_stream)
            fail(index, message);
    });
    connect(&m_output, &AudioOutput::failed, this, [this](quint64 stream, const QString &message) {
        if (stream == m_stream)
            fail(m_index, message);
    });

    m_timer.setInterval(UPDATE_MS);
    connect(&m_timer, &QTimer::timeout, this, &Player::update);
    m_thread.start();
}

Player::~Player()
{
    endStream();
    m_output.close();
    m_thread.quit();
    m_thread.wait();
}

double Player::duration() const
{
    return m_index >= 0 ? m_items.at(m_index).seconds : 0.0;
}

void Player::setItems(const QList<PlaylistItem> &items, int index, double position)
{
    m_items = items;
    if (items.isEmpty()) {
        stop();
        setPlace(-1, 0.0);
        return;
    }
    moveTo(index, position);
}

void Player::moveTo(int index, double position)
{
    if (index < 0 || index >= m_items.size())
        return;
    setPlace(index, qBound(0.0, position, m_items.at(index).seconds));
    if (m_state != State::Stopped)
        startStream();
}

void Player::previous()
{
    const bool isAtStart = m_position < RESTART_SECONDS && m_index > 0;
    moveTo(isAtStart ? m_index - 1 : m_index);
}

void Player::play()
{
    if (m_state == State::Playing || m_index < 0)
        return;
    const bool wasPaused = (m_state == State::Paused);
    setState(State::Playing);
    if (!wasPaused)
        startStream();
    else if (m_isOutputStarted)
        m_output.resume();
    else if (m_isReady)
        startOutput();
}

void Player::pause()
{
    if (m_state != State::Playing)
        return;
    update();
    if (m_state != State::Playing)
        return;
    setState(State::Paused);
    m_output.suspend();
}

void Player::stop()
{
    if (m_state == State::Stopped)
        return;
    endStream();
    m_output.close();
    QMetaObject::invokeMethod(m_decoder, &Decoder::close);
    setState(State::Stopped);
    setPlace(m_index, 0.0);
}

void Player::setVolume(double volume)
{
    m_output.setVolume(QAudio::convertVolume(volume, QAudio::LogarithmicVolumeScale,
                                             QAudio::LinearVolumeScale));
}

void Player::setDevice(const QAudioDevice &device)
{
    m_output.setDevice(device);
    /* The list of devices also changes when DSD takes one from the system */
    const bool isUnused = m_isReady && m_format.isDsd();
    if (m_state != State::Stopped && !isUnused)
        startStream();
}

void Player::setDsdOutput(const DsdOutputInfo &output)
{
    m_output.setDsdOutput(output);
    if (m_state != State::Stopped)
        startStream();
}

void Player::setState(State state)
{
    m_state = state;
    if (state == State::Playing)
        m_timer.start();
    else
        m_timer.stop();
    emit stateChanged();
}

void Player::setPlace(int index, double position)
{
    const bool isOtherIndex = (index != m_index);
    m_index = index;
    m_position = position;
    if (isOtherIndex)
        emit indexChanged();
    emit positionChanged();
}

/** Decode from the current place. The output follows when there are samples. */
void Player::startStream()
{
    endStream();

    Decoder::Request request;
    request.stream = m_stream;
    request.items = m_items;
    request.index = m_index;
    request.seconds = m_position;
    request.output = m_output.capabilities();
    if (!request.output.dsd.error.isEmpty()) {
        fail(m_index, request.output.dsd.error);
        return;
    }
    if (request.output.sampleRates.isEmpty() && request.output.dsd.sampleRates.isEmpty()) {
        fail(m_index, tr("There is no sound device that can be used."));
        return;
    }
    QMetaObject::invokeMethod(m_decoder, [decoder = m_decoder, request] { decoder->start(request); });
}

/** Silence. Whatever still comes from the decoder or the output belongs to an old stream. */
void Player::endStream()
{
    ++m_stream;
    m_output.stop();
    m_output.queue().restart(m_stream);
    m_decoder->interrupt();
    m_isReady = false;
    m_isOutputStarted = false;
    m_next.reset();
}

void Player::startOutput()
{
    m_isOutputStarted = true;
    m_output.start(m_stream, m_format);
}

/** Follow what is audible */
void Player::update()
{
    if (!m_isOutputStarted)
        return;
    const AudioQueue::Position audible = m_output.queue().audible();
    if (audible.item >= 0)
        setPlace(audible.item, audible.seconds);
    if (!audible.ended || !m_next)
        return;

    if (*m_next >= 0) {
        moveTo(*m_next);
    } else {
        stop();
        setPlace(0, 0.0);
    }
}

void Player::fail(int index, const QString &message)
{
    setPlace(index, m_position);
    stop();
    emit failed(index, message);
}
