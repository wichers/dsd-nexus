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

#ifndef PLAYER_AUDIOOUTPUT_H
#define PLAYER_AUDIOOUTPUT_H

#include <QAudioDevice>
#include <QAudioFormat>
#include <QObject>
#include <QThread>

#include <atomic>
#include <memory>

#include "audioqueue.h"

class QAudioSink;

/** @brief What a sound device can play, as 32-bit float samples */
struct OutputCapabilities {
    QList<int> sampleRates;         ///< Best one first; empty without a device
    int channels = 0;               ///< Number of speakers
};

/** @brief Plays what is in its queue */
class AudioOutput : public QObject
{
    Q_OBJECT

public:
    explicit AudioOutput(QObject *parent = nullptr) : QObject(parent) {}

    AudioQueue &queue() { return m_queue; }

    /** @brief Device for the next start(); one that is null stands for the default device */
    virtual void setDevice(const QAudioDevice &device) = 0;
    virtual OutputCapabilities capabilities() const = 0;

    /** @brief Play a stream of the queue from its start */
    virtual void start(quint64 stream, const QAudioFormat &format) = 0;
    /** @brief Silence at once; what the device has not played yet is dropped */
    virtual void stop() = 0;
    virtual void suspend() = 0;
    virtual void resume() = 0;
    /** @param volume Factor for the samples, up to 1 */
    virtual void setVolume(double volume) = 0;

    /** @brief Bytes that the device has read from the queue but not played */
    virtual qint64 latency() const = 0;

signals:
    void failed(quint64 stream, const QString &message);

protected:
    AudioQueue m_queue;
};

/**
 * @brief Plays through Qt Multimedia
 *
 * The device is served by a thread of its own, so that a busy window does not interrupt the sound.
 */
class DeviceOutput : public AudioOutput
{
    Q_OBJECT

public:
    explicit DeviceOutput(QObject *parent = nullptr);
    ~DeviceOutput() override;

    void setDevice(const QAudioDevice &device) override;
    OutputCapabilities capabilities() const override;
    void start(quint64 stream, const QAudioFormat &format) override;
    void stop() override;
    void suspend() override;
    void resume() override;
    void setVolume(double volume) override;
    qint64 latency() const override { return m_latency; }

private:
    QAudioDevice device() const;
    void dropSink();

    QAudioDevice m_device;
    QThread m_thread;
    QObject m_context;                      ///< Lives in the thread, to run functions there
    std::unique_ptr<QAudioSink> m_sink;     ///< Only for the thread
    double m_volume = 1.0;                  ///< Only for the thread
    std::atomic<qint64> m_latency{0};
};

#endif // PLAYER_AUDIOOUTPUT_H
