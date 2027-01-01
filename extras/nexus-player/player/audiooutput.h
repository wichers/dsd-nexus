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
#include <QElapsedTimer>
#include <QObject>
#include <QThread>

#include <atomic>
#include <memory>

#include "audioqueue.h"
#include "dsddevice.h"
#include "streamformat.h"

class QAudioSink;

/** @brief What the chosen devices can play */
struct OutputCapabilities {
    QList<int> sampleRates;         ///< Of PCM, best one first; empty without a device
    int channels = 0;               ///< Number of speakers for PCM
    DsdSupport dsd;                 ///< Of DSD without conversion. An error only if that was chosen.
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
    /** @brief Outputs for DSD without conversion that are there now */
    virtual QList<DsdOutputInfo> dsdOutputs() const = 0;
    /** @brief Output for the DSD of the next start(); one that is null converts to PCM */
    virtual void setDsdOutput(const DsdOutputInfo &output) = 0;
    virtual OutputCapabilities capabilities() = 0;

    /** @brief Play a stream of the queue from its start */
    virtual void start(quint64 stream, const StreamFormat &format) = 0;
    /** @brief Silence, soon followed by another start() */
    virtual void stop() = 0;
    /** @brief Silence, and give back a device that others cannot use at the same time */
    virtual void close() = 0;
    virtual void suspend() = 0;
    virtual void resume() = 0;
    /** @param volume Factor for the samples, up to 1. Has no effect on DSD. */
    virtual void setVolume(double volume) = 0;

signals:
    void failed(quint64 stream, const QString &message);

protected:
    AudioQueue m_queue;
};

/**
 * @brief Plays PCM through Qt Multimedia, and DSD through a DsdDevice
 *
 * Between two streams of DSD in the same format the device stays open and gets silence. A DAC would
 * have to find the signal again otherwise, which can take a second and click.
 *
 * The devices are served by a thread of its own, so that a busy window does not interrupt the sound.
 */
class DeviceOutput : public AudioOutput
{
    Q_OBJECT

public:
    explicit DeviceOutput(QObject *parent = nullptr);
    ~DeviceOutput() override;

    void setDevice(const QAudioDevice &device) override;
    QList<DsdOutputInfo> dsdOutputs() const override;
    void setDsdOutput(const DsdOutputInfo &output) override;
    OutputCapabilities capabilities() override;
    void start(quint64 stream, const StreamFormat &format) override;
    void stop() override;
    void close() override;
    void suspend() override;
    void resume() override;
    void setVolume(double volume) override;

private:
    QAudioDevice device() const;
    void startPcm(quint64 stream, const StreamFormat &format, const QAudioDevice &device);
    void startDsd(quint64 stream, const StreamFormat &format, const DsdOutputInfo &output);
    void openDsd();
    void resetDsd();
    void dropSink();

    QAudioDevice m_device;
    DsdOutputInfo m_dsdOutput;
    DsdSupport m_dsdSupport;                ///< Asked once, because the device has to be free for that
    QThread m_thread;
    QObject m_context;                      ///< Lives in the thread, to run functions there
    std::unique_ptr<QAudioSink> m_sink;     ///< Only for the thread
    double m_volume = 1.0;                  ///< Only for the thread

    std::unique_ptr<DsdDevice> m_dsd;       ///< Only for the thread
    DsdOutputInfo m_usedOutput;             ///< Of m_dsd
    StreamFormat m_usedFormat;              ///< Of m_dsd
    std::atomic<quint64> m_dsdStream{0};
    quint64 m_dsdNumber = 0;                ///< Counts the devices that were opened
    QElapsedTimer m_dsdAge;                 ///< Since m_dsd was opened
    int m_quickResets = 0;                  ///< In a row
    bool m_isSuspended = false;             ///< Only for the thread
};

#endif // PLAYER_AUDIOOUTPUT_H
