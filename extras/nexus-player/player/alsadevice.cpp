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

#include "channels.h"
#include "devicereservation.h"
#include "dsddevice.h"
#include "dsdfeed.h"

#include <QByteArray>
#include <QElapsedTimer>
#include <QThread>

#include <alsa/asoundlib.h>

namespace {

constexpr unsigned BUFFER_US = 100000;
constexpr unsigned PERIOD_US = BUFFER_US / 4;
constexpr int RELEASE_MS = 2000;            /* For a sound server that gives up the card */
constexpr int RETRY_MS = 50;

struct Format {
    snd_pcm_format_t format;
    DsdLayout layout;
};

/** Formats of the device, best one first */
QList<Format> formatsOf(DsdTransport transport)
{
    if (transport == DsdTransport::Dop) {
        return {{SND_PCM_FORMAT_S32_LE, DsdLayout::Dop32},
                {SND_PCM_FORMAT_S24_3LE, DsdLayout::Dop24},
                {SND_PCM_FORMAT_S24_LE, DsdLayout::Dop24In32}};
    }
    return {{SND_PCM_FORMAT_DSD_U32_BE, DsdLayout::Words32Be},
            {SND_PCM_FORMAT_DSD_U32_LE, DsdLayout::Words32Le},
            {SND_PCM_FORMAT_DSD_U16_BE, DsdLayout::Words16Be},
            {SND_PCM_FORMAT_DSD_U16_LE, DsdLayout::Words16Le},
            {SND_PCM_FORMAT_DSD_U8, DsdLayout::Bytes}};
}

class HwParams
{
public:
    HwParams() { snd_pcm_hw_params_malloc(&m_params); }
    ~HwParams() { snd_pcm_hw_params_free(m_params); }
    Q_DISABLE_COPY(HwParams)
    operator snd_pcm_hw_params_t *() { return m_params; }

private:
    snd_pcm_hw_params_t *m_params = nullptr;
};

/**
 * Limit the parameters to a format in which the device plays the source
 * @return false if there is none
 */
bool chooseFormat(snd_pcm_t *pcm, snd_pcm_hw_params_t *params, DsdTransport transport, int dsdRate,
                  int channels, DsdLayout *layout)
{
    for (const Format &format : formatsOf(transport)) {
        const auto rate = static_cast<unsigned>(DsdFeed::deviceRate(dsdRate, format.layout));
        for (const int count : Channels::deviceCounts(channels)) {
            if (snd_pcm_hw_params_any(pcm, params) >= 0
                && snd_pcm_hw_params_set_rate_resample(pcm, params, 0) >= 0
                && snd_pcm_hw_params_set_access(pcm, params, SND_PCM_ACCESS_RW_INTERLEAVED) >= 0
                && snd_pcm_hw_params_set_format(pcm, params, format.format) >= 0
                && snd_pcm_hw_params_set_channels(pcm, params, static_cast<unsigned>(count)) >= 0
                && snd_pcm_hw_params_set_rate(pcm, params, rate, 0) >= 0) {
                *layout = format.layout;
                return true;
            }
        }
    }
    return false;
}

DsdSupport supportOf(snd_pcm_t *pcm, DsdTransport transport)
{
    HwParams params;
    DsdLayout layout;
    DsdSupport support;
    for (const int rate : DsdDevice::sampleRates()) {
        if (chooseFormat(pcm, params, transport, rate, 2, &layout))
            support.sampleRates << rate;
    }
    if (support.sampleRates.isEmpty())
        support.error = DsdDevice::noDsdText();
    else
        support.channels =
            chooseFormat(pcm, params, transport, support.sampleRates.first(), 6, &layout) ? 6 : 2;
    return support;
}

QList<Channels::Speaker> speakersOf(snd_pcm_t *pcm, int channels)
{
    snd_pcm_chmap_t *map = snd_pcm_get_chmap(pcm);
    if (!map)
        return Channels::usualSpeakers(channels);

    QList<Channels::Speaker> speakers;
    for (unsigned i = 0; i < map->channels; ++i) {
        switch (map->pos[i]) {
        case SND_CHMAP_FL:  speakers << QAudioFormat::FrontLeft; break;
        case SND_CHMAP_FR:  speakers << QAudioFormat::FrontRight; break;
        case SND_CHMAP_FC:  speakers << QAudioFormat::FrontCenter; break;
        case SND_CHMAP_LFE: speakers << QAudioFormat::LFE; break;
        case SND_CHMAP_RL:  speakers << QAudioFormat::BackLeft; break;
        case SND_CHMAP_RR:  speakers << QAudioFormat::BackRight; break;
        case SND_CHMAP_SL:  speakers << QAudioFormat::SideLeft; break;
        case SND_CHMAP_SR:  speakers << QAudioFormat::SideRight; break;
        default:            speakers << QAudioFormat::UnknownPosition; break;
        }
    }
    free(map);
    /* Devices with names for none of their channels */
    return speakers.contains(QAudioFormat::FrontLeft) ? speakers : Channels::usualSpeakers(channels);
}

QString idOf(const char *card, int device)
{
    return QStringLiteral("hw:CARD=%1,DEV=%2").arg(QString::fromUtf8(card)).arg(device);
}

/** Number of the card in an id from idOf(), or -1 */
int cardOf(const QString &id)
{
    const QString card = id.section(QStringLiteral("CARD="), 1).section(QLatin1Char(','), 0, 0);
    return card.isEmpty() ? -1 : snd_card_get_index(card.toUtf8().constData());
}

/** An open device, with the card reserved */
class Handle
{
public:
    Handle() = default;
    ~Handle()
    {
        if (m_pcm)
            snd_pcm_close(m_pcm);
    }
    Q_DISABLE_COPY(Handle)

    bool open(const QString &id, QString *error)
    {
        const int card = cardOf(id);
        if (card >= 0) {
            m_reservation = std::make_unique<DeviceReservation>(card);
            if (!m_reservation->acquire()) {
                *error = DsdDevice::inUseText();
                return false;
            }
        }

        QElapsedTimer timer;
        timer.start();
        int result;
        do {
            result = snd_pcm_open(&m_pcm, id.toUtf8().constData(), SND_PCM_STREAM_PLAYBACK,
                                  SND_PCM_NONBLOCK);
            if (result == -EBUSY)
                QThread::msleep(RETRY_MS);
        } while (result == -EBUSY && timer.elapsed() < RELEASE_MS);

        if (result < 0) {
            m_pcm = nullptr;
            *error = result == -EBUSY                       ? DsdDevice::inUseText()
                     : result == -ENODEV || result == -ENOENT ? DsdDevice::missingText()
                                                              : DsdDevice::failedText(snd_strerror(result));
            return false;
        }
        snd_pcm_nonblock(m_pcm, 0);
        return true;
    }

    snd_pcm_t *pcm() const { return m_pcm; }

private:
    std::unique_ptr<DeviceReservation> m_reservation;
    snd_pcm_t *m_pcm = nullptr;
};

class AlsaDevice : public DsdDevice
{
public:
    explicit AlsaDevice(const DsdOutputInfo &output) : m_output(output) {}
    ~AlsaDevice() override
    {
        m_isStopping = true;
        if (m_thread)
            m_thread->wait();
        if (m_handle.pcm())
            snd_pcm_drop(m_handle.pcm());
    }

    bool start(AudioQueue &queue, const StreamFormat &format, QString *error) override;
    void setSuspended(bool suspended) override { m_feed->setSuspended(suspended); }

private:
    void run();

    const DsdOutputInfo m_output;
    Handle m_handle;
    std::unique_ptr<DsdFeed> m_feed;
    snd_pcm_uframes_t m_period = 0;
    std::unique_ptr<QThread> m_thread;
    std::atomic<bool> m_isStopping{false};
};

bool AlsaDevice::start(AudioQueue &queue, const StreamFormat &format, QString *error)
{
    if (!m_handle.open(m_output.id, error))
        return false;

    snd_pcm_t *pcm = m_handle.pcm();
    HwParams params;
    DsdLayout layout;
    if (!chooseFormat(pcm, params, m_output.transport, format.sampleRate, format.channels, &layout)) {
        *error = noDsdText();
        return false;
    }

    unsigned bufferUs = BUFFER_US;
    unsigned periodUs = PERIOD_US;
    snd_pcm_uframes_t bufferSize = 0;
    unsigned channels = 0;
    snd_pcm_hw_params_set_buffer_time_near(pcm, params, &bufferUs, nullptr);
    snd_pcm_hw_params_set_period_time_near(pcm, params, &periodUs, nullptr);
    int result = snd_pcm_hw_params(pcm, params);
    if (result >= 0)
        result = snd_pcm_get_params(pcm, &bufferSize, &m_period);
    if (result >= 0)
        result = snd_pcm_hw_params_get_channels(params, &channels);
    if (result < 0) {
        *error = failedText(snd_strerror(result));
        return false;
    }
    /* A device can take 32 bits and play fewer */
    const int bits = snd_pcm_hw_params_get_sbits(params);
    if (m_output.transport == DsdTransport::Dop && bits > 0 && bits < 24) {
        *error = noDsdText();
        return false;
    }

    const QList<int> route =
        Channels::route(format.channels, speakersOf(pcm, static_cast<int>(channels)));
    if (route.isEmpty()) {
        *error = noDsdText();
        return false;
    }
    m_feed = std::make_unique<DsdFeed>(queue, format, layout, route);
    m_feed->setDelay(static_cast<qint64>(bufferSize));

    /* Start when the buffer is full */
    snd_pcm_sw_params_t *software = nullptr;
    snd_pcm_sw_params_malloc(&software);
    snd_pcm_sw_params_current(pcm, software);
    snd_pcm_sw_params_set_start_threshold(pcm, software, bufferSize / m_period * m_period);
    result = snd_pcm_sw_params(pcm, software);
    snd_pcm_sw_params_free(software);
    if (result < 0) {
        *error = failedText(snd_strerror(result));
        return false;
    }

    m_thread.reset(QThread::create([this] { run(); }));
    m_thread->start(QThread::TimeCriticalPriority);
    return true;
}

void AlsaDevice::run()
{
    snd_pcm_t *pcm = m_handle.pcm();
    QByteArray block(static_cast<qsizetype>(m_period) * m_feed->frameBytes(), 0);
    while (!m_isStopping) {
        m_feed->read(block.data(), static_cast<int>(m_period));
        snd_pcm_uframes_t done = 0;
        while (done < m_period && !m_isStopping) {
            const char *data = block.constData() + static_cast<qsizetype>(done) * m_feed->frameBytes();
            snd_pcm_sframes_t result = snd_pcm_writei(pcm, data, m_period - done);
            if (result >= 0)
                done += static_cast<snd_pcm_uframes_t>(result);
            else    /* After an interruption the device goes on */
                result = snd_pcm_recover(pcm, static_cast<int>(result), 1);
            if (result < 0) {
                onFailure(stoppedText());
                return;
            }
        }
        snd_pcm_sframes_t delay = 0;
        if (snd_pcm_delay(pcm, &delay) == 0)
            m_feed->setDelay(delay);
    }
}

/** Outputs of a device, which stays available to other programs */
QList<DsdTransport> transportsOf(const QString &id)
{
    const QList<DsdTransport> all{DsdTransport::Native, DsdTransport::Dop};
    snd_pcm_t *pcm = nullptr;
    const int result = snd_pcm_open(&pcm, id.toUtf8().constData(), SND_PCM_STREAM_PLAYBACK,
                                    SND_PCM_NONBLOCK);
    if (result == -EBUSY)
        return all;     /* Playing on it tells more, because that waits until the device is free */
    if (result < 0)
        return {};
    QList<DsdTransport> transports;
    for (const DsdTransport transport : all) {
        if (!supportOf(pcm, transport).sampleRates.isEmpty())
            transports << transport;
    }
    snd_pcm_close(pcm);
    return transports;
}

QList<DsdOutputInfo> list()
{
    QList<DsdOutputInfo> outputs;
    snd_ctl_card_info_t *card = nullptr;
    snd_pcm_info_t *info = nullptr;
    snd_ctl_card_info_malloc(&card);
    snd_pcm_info_malloc(&info);

    int number = -1;
    while (snd_card_next(&number) >= 0 && number >= 0) {
        snd_ctl_t *control = nullptr;
        if (snd_ctl_open(&control, QByteArray("hw:" + QByteArray::number(number)).constData(), 0) < 0)
            continue;
        int device = -1;
        while (snd_ctl_card_info(control, card) >= 0
               && snd_ctl_pcm_next_device(control, &device) >= 0 && device >= 0) {
            snd_pcm_info_set_device(info, static_cast<unsigned>(device));
            snd_pcm_info_set_subdevice(info, 0);
            snd_pcm_info_set_stream(info, SND_PCM_STREAM_PLAYBACK);
            if (snd_ctl_pcm_info(control, info) < 0)
                continue;       /* Only records */
            const QString id = idOf(snd_ctl_card_info_get_id(card), device);
            QString name = QString::fromUtf8(snd_pcm_info_get_name(info));
            if (name.isEmpty())
                name = QString::fromUtf8(snd_pcm_info_get_id(info));
            name.prepend(QString::fromUtf8(snd_ctl_card_info_get_name(card)) + QStringLiteral(", "));
            for (const DsdTransport transport : transportsOf(id))
                outputs << DsdOutputInfo{&alsaBackend, id, name, transport};
        }
        snd_ctl_close(control);
    }
    snd_pcm_info_free(info);
    snd_ctl_card_info_free(card);
    return outputs;
}

DsdSupport probe(const DsdOutputInfo &output)
{
    DsdSupport support;
    Handle handle;
    if (handle.open(output.id, &support.error))
        support = supportOf(handle.pcm(), output.transport);
    return support;
}

std::unique_ptr<DsdDevice> create(const DsdOutputInfo &output)
{
    return std::make_unique<AlsaDevice>(output);
}

} // namespace

const DsdBackend alsaBackend{list, probe, create};
