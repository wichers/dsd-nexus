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

#include "decoder.h"
#include "channels.h"

#include <QMutexLocker>

namespace {

constexpr double QUEUE_SECONDS = 2.0;       /* Bridges a slow disk or a busy processor */
constexpr double READY_SECONDS = 0.4;
constexpr int REFILL_MS = 100;
constexpr int FRAMES_PER_SECOND = 75;

} // namespace

Decoder::Decoder(AudioQueue &queue)
    : m_queue(queue)
    , m_timer(this)
    , m_pipe(nullptr, &dsdpipe_destroy)
{
    m_timer.setSingleShot(true);
    connect(&m_timer, &QTimer::timeout, this, &Decoder::step);
}

void Decoder::start(const Request &request)
{
    if (request.stream != m_queue.stream())
        return;

    m_timer.stop();
    m_request = request;
    m_index = request.index;
    m_isReady = false;

    QString error;
    if (!openItem(m_index, &error) || !seek(m_index, request.seconds, &error)) {
        emit failed(m_request.stream, m_index, error);
        return;
    }
    step();
}

void Decoder::close()
{
    m_timer.stop();
    closePipe();
    m_request = Request();      /* The openers of its items can hold sources */
}

void Decoder::interrupt()
{
    const QMutexLocker locker(&m_pipeMutex);
    if (m_pipe)
        dsdpipe_cancel(m_pipe.get());
}

/** The old one is destroyed outside of the lock, because that can wait for a network */
void Decoder::setPipe(Source::Pipe pipe)
{
    {
        const QMutexLocker locker(&m_pipeMutex);
        m_pipe.swap(pipe);
    }
    pipe.reset();
    m_owner.reset();
}

void Decoder::closePipe()
{
    setPipe({nullptr, &dsdpipe_destroy});
}

bool Decoder::openItem(int index, QString *error)
{
    const PlaylistItem &item = m_request.items.at(index);
    const bool isOpen = m_pipe && m_path == item.path && m_area == item.area;
    const bool isStarted = isOpen && !dsdpipe_is_cancelled(m_pipe.get())
        && m_output.sampleRates == m_request.output.sampleRates
        && m_output.channels == m_request.output.channels
        && m_output.dsd == m_request.output.dsd;
    if (isStarted)
        return true;

    m_output = m_request.output;
    if (isOpen) {
        dsdpipe_play_stop(m_pipe.get());
        dsdpipe_reset(m_pipe.get());
    } else {
        closePipe();
        m_path = item.path;
        m_area = item.area;
        setPipe(Source::create(error));
        if (!m_pipe)
            return false;
    }
    /* An interrupt() from before this point was lost; those that follow are noticed */
    if (m_request.stream != m_queue.stream())
        return false;

    if (!isOpen) {
        *error = item.open ? item.open(m_pipe.get(), m_owner)
                           : Source::setFile(m_pipe.get(), item.path, item.area);
    }
    if (!error->isEmpty() || !startPipe(error)) {
        closePipe();
        return false;
    }
    return true;
}

bool Decoder::startPipe(QString *error)
{
    dsdpipe_format_t format = {};
    int result = dsdpipe_get_source_format(m_pipe.get(), &format);
    const bool isDsd = result == DSDPIPE_OK
        && m_output.dsd.canPlay(static_cast<int>(format.sample_rate), format.channel_count);
    if (result == DSDPIPE_OK)
        result = isDsd ? dsdpipe_play_start_dsd(m_pipe.get(), &format) : startPcm(&format);
    if (result == DSDPIPE_ERROR_UNSUPPORTED) {
        *error = tr("The sound device has no sample rate that this file can be converted to.");
        return false;
    }
    if (result != DSDPIPE_OK) {
        *error = Source::errorText(m_pipe.get(), result);
        return false;
    }

    m_source = {isDsd ? StreamFormat::Type::Dsd : StreamFormat::Type::Pcm,
                static_cast<int>(format.sample_rate), format.channel_count};
    m_format = m_source;
    const bool hasSpeakers = m_source.channels <= m_output.channels
        && Channels::config(m_source.channels) != QAudioFormat::ChannelConfigUnknown;
    if (!isDsd && !hasSpeakers)
        m_format.channels = 2;
    return true;
}

int Decoder::startPcm(dsdpipe_format_t *format)
{
    int result = DSDPIPE_ERROR_UNSUPPORTED;
    for (const int rate : m_output.sampleRates) {
        result = dsdpipe_set_pcm_sample_rate(m_pipe.get(), rate);
        if (result == DSDPIPE_OK)
            result = dsdpipe_play_start(m_pipe.get(), format);
        if (result != DSDPIPE_ERROR_UNSUPPORTED)
            break;
    }
    return result;
}

bool Decoder::seek(int index, double seconds, QString *error)
{
    const PlaylistItem &item = m_request.items.at(index);
    const quint32 last = item.frames > 0 ? item.frames - 1 : 0;
    const quint32 frame = qMin(static_cast<quint32>(qMax(0.0, seconds) * FRAMES_PER_SECOND), last);

    const int result = dsdpipe_play_seek(m_pipe.get(), static_cast<uint8_t>(item.track), frame);
    if (result != DSDPIPE_OK) {
        *error = Source::errorText(m_pipe.get(), result);
        return false;
    }
    m_start = static_cast<double>(frame) / FRAMES_PER_SECOND;
    m_frames = 0;
    return true;
}

void Decoder::step()
{
    if (m_queue.queuedSeconds() >= QUEUE_SECONDS) {
        m_timer.start(REFILL_MS);
        return;
    }

    const void *samples = nullptr;
    size_t size = 0;
    const int result = dsdpipe_play_read(m_pipe.get(), &samples, &size);
    if (result != DSDPIPE_OK) {
        emit failed(m_request.stream, m_index, Source::errorText(m_pipe.get(), result));
        return;
    }
    if (size == 0) {
        goToNextItem();
        return;
    }

    const size_t frames = size / static_cast<size_t>(m_source.frameBytes());
    AudioQueue::Chunk chunk;
    chunk.frameBytes = m_format.frameBytes();
    chunk.item = m_index;
    chunk.seconds = m_start + static_cast<double>(m_frames) / m_source.frameRate();
    chunk.duration = static_cast<double>(frames) / m_source.frameRate();
    if (m_format == m_source) {
        chunk.samples = QByteArray(static_cast<const char *>(samples), static_cast<qsizetype>(size));
    } else {
        chunk.samples.resize(static_cast<qsizetype>(frames) * chunk.frameBytes);
        Channels::mixToStereo(static_cast<const float *>(samples), m_source.channels, frames,
                              reinterpret_cast<float *>(chunk.samples.data()));
    }
    m_frames += static_cast<qint64>(frames);

    if (!m_queue.push(m_request.stream, chunk))
        return;
    if (m_queue.queuedSeconds() >= READY_SECONDS)
        setReady();
    m_timer.start(0);
}

void Decoder::goToNextItem()
{
    const int next = m_index + 1;
    const bool isLast = (next >= m_request.items.size());
    const StreamFormat format = m_format;

    setReady();
    /* An item that fails to open here fails again, with a message, in a stream of its own */
    QString error;
    if (!isLast && openItem(next, &error) && m_format == format && seek(next, 0.0, &error)) {
        m_index = next;
        m_timer.start(0);
        return;
    }
    m_queue.finish(m_request.stream);
    emit finished(m_request.stream, isLast ? -1 : next);
}

void Decoder::setReady()
{
    if (m_isReady)
        return;
    m_isReady = true;
    emit ready(m_request.stream, m_format, m_format.channels < m_source.channels);
}
