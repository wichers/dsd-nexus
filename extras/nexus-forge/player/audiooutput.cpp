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

#include "audiooutput.h"
#include "channels.h"

#include <QAudioSink>
#include <QMediaDevices>

namespace {

/* Long enough for a busy computer, and hardly noticed when the volume changes */
constexpr qint64 BUFFER_US = 200000;
/* A device that wants a reset again and again right after it was opened does not work */
constexpr qint64 QUICK_RESET_MS = 1000;
constexpr int MAX_QUICK_RESETS = 3;

QAudioFormat pcmFormat(int sampleRate, int channels)
{
    QAudioFormat format;
    format.setSampleFormat(QAudioFormat::Float);
    format.setSampleRate(sampleRate);
    format.setChannelConfig(Channels::config(channels));
    return format;
}

} // namespace

DeviceOutput::DeviceOutput(QObject *parent)
    : AudioOutput(parent)
{
    m_context.moveToThread(&m_thread);
    m_queue.moveToThread(&m_thread);
    m_thread.start(QThread::TimeCriticalPriority);
}

DeviceOutput::~DeviceOutput()
{
    close();
    m_thread.quit();    /* after the functions that wait to run */
    m_thread.wait();
}

QAudioDevice DeviceOutput::device() const
{
    return m_device.isNull() ? QMediaDevices::defaultAudioOutput() : m_device;
}

void DeviceOutput::setDevice(const QAudioDevice &device)
{
    m_device = device;
}

QList<DsdOutputInfo> DeviceOutput::dsdOutputs() const
{
    QList<DsdOutputInfo> outputs;
    for (const DsdBackend *backend : DsdBackend::all())
        outputs << backend->list();
    return outputs;
}

void DeviceOutput::setDsdOutput(const DsdOutputInfo &output)
{
    m_dsdOutput = output;
    m_dsdSupport = {};
}

OutputCapabilities DeviceOutput::capabilities()
{
    if (!m_dsdOutput.isNull() && m_dsdSupport.sampleRates.isEmpty()) {
        QMetaObject::invokeMethod(&m_context, [this] {
            m_dsd.reset();
            m_dsdSupport = m_dsdOutput.backend->probe(m_dsdOutput);
        }, Qt::BlockingQueuedConnection);
    }

    OutputCapabilities capabilities;
    capabilities.dsd = m_dsdSupport;
    const QAudioDevice device = this->device();
    if (device.isNull())
        return capabilities;

    const QAudioFormat preferred = device.preferredFormat();
    capabilities.channels = preferred.channelCount();
    for (const int rate : {preferred.sampleRate(), 48000, 44100, 96000, 88200, 192000, 176400}) {
        if (!capabilities.sampleRates.contains(rate) && device.isFormatSupported(pcmFormat(rate, 2)))
            capabilities.sampleRates << rate;
    }
    return capabilities;
}

void DeviceOutput::start(quint64 stream, const StreamFormat &format)
{
    QMetaObject::invokeMethod(&m_context, [this, stream, format, device = device(), output = m_dsdOutput] {
        dropSink();
        m_isSuspended = false;
        if (format.isDsd())
            startDsd(stream, format, output);
        else
            startPcm(stream, format, device);
    });
}

void DeviceOutput::startPcm(quint64 stream, const StreamFormat &format, const QAudioDevice &device)
{
    m_dsd.reset();

    const QAudioFormat pcm = pcmFormat(format.sampleRate, format.channels);
    m_sink = std::make_unique<QAudioSink>(device, pcm);
    m_sink->setBufferSize(pcm.bytesForDuration(BUFFER_US));
    m_sink->setVolume(m_volume);
    connect(m_sink.get(), &QAudioSink::stateChanged, &m_context, [this, stream](QAudio::State state) {
        if (state == QAudio::StoppedState && m_sink->error() != QAudio::NoError)
            emit failed(stream, tr("The sound device stopped working."));
    });

    m_queue.play(stream);
    m_sink->start(&m_queue);
    m_queue.setLatency(m_sink->bufferSize());
    if (m_sink->state() == QAudio::StoppedState)
        emit failed(stream, tr("The sound device cannot be opened."));
}

void DeviceOutput::startDsd(quint64 stream, const StreamFormat &format, const DsdOutputInfo &output)
{
    m_dsdStream = stream;
    if (m_dsd && m_usedOutput == output && m_usedFormat == format) {
        m_dsd->setSuspended(false);
        m_queue.play(stream, format.silence());
        return;
    }

    m_usedOutput = output;
    m_usedFormat = format;
    m_quickResets = 0;
    m_queue.play(stream, format.silence());
    openDsd();
}

void DeviceOutput::openDsd()
{
    m_dsd.reset();      /* Before the new one, because both can need the same driver */
    m_dsd = m_usedOutput.backend->create(m_usedOutput);
    m_dsd->onFailure = [this](const QString &message) { emit failed(m_dsdStream, message); };
    m_dsd->onReset = [this, number = ++m_dsdNumber] {
        QMetaObject::invokeMethod(&m_context, [this, number] {
            if (m_dsd && number == m_dsdNumber)
                resetDsd();
        }, Qt::QueuedConnection);
    };
    m_dsdAge.start();
    QString error;
    if (!m_dsd->start(m_queue, m_usedFormat, &error)) {
        m_dsd.reset();
        emit failed(m_dsdStream, error);
    }
}

/** Go on with a new device, at the same place. In a pause, resume() opens it. */
void DeviceOutput::resetDsd()
{
    m_quickResets = m_dsdAge.elapsed() < QUICK_RESET_MS ? m_quickResets + 1 : 0;
    m_dsd.reset();
    if (m_quickResets > MAX_QUICK_RESETS)
        emit failed(m_dsdStream, DsdDevice::stoppedText());
    else if (!m_isSuspended)
        openDsd();
}

void DeviceOutput::dropSink()
{
    if (!m_sink)
        return;
    m_sink->disconnect(&m_context);
    m_sink->reset();
    m_sink.reset();
}

void DeviceOutput::stop()
{
    QMetaObject::invokeMethod(&m_context, [this] { dropSink(); });
}

void DeviceOutput::close()
{
    QMetaObject::invokeMethod(&m_context, [this] {
        dropSink();
        m_dsd.reset();
    });
}

void DeviceOutput::suspend()
{
    QMetaObject::invokeMethod(&m_context, [this] {
        m_isSuspended = true;
        if (m_sink)
            m_sink->suspend();
        if (m_dsd)
            m_dsd->setSuspended(true);
    });
}

void DeviceOutput::resume()
{
    QMetaObject::invokeMethod(&m_context, [this] {
        m_isSuspended = false;
        if (m_sink)
            m_sink->resume();
        else if (m_dsd)
            m_dsd->setSuspended(false);
        else
            openDsd();
    });
}

void DeviceOutput::setVolume(double volume)
{
    QMetaObject::invokeMethod(&m_context, [this, volume] {
        m_volume = volume;
        if (m_sink)
            m_sink->setVolume(volume);
    });
}
