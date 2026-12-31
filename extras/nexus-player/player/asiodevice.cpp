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

#include "asiodriver.h"
#include "channels.h"
#include "comscope.h"
#include "dsddevice.h"
#include "dsdfeed.h"

#include <QSettings>

#include <wrl/client.h>

/* The driver of the DAC, without the sound system of Windows in between. The only way for native
   DSD on Windows. */

using Microsoft::WRL::ComPtr;

namespace {

/** Samples a second that the driver counts, which are single bits for DSD */
double driverRate(DsdTransport transport, int dsdRate)
{
    return transport == DsdTransport::Native ? dsdRate : dsdRate / 16;
}

/** A driver, ready to be asked in the mode for the transport */
class Driver
{
public:
    explicit Driver(const DsdOutputInfo &output) : m_output(output) {}
    ~Driver()
    {
        if (m_isDsd)
            setMode(Asio::IoFormat::Pcm);   /* What other programs expect */
    }
    Q_DISABLE_COPY(Driver)

    bool open(QString *error)
    {
        CLSID classId;
        const HRESULT result = CLSIDFromString(reinterpret_cast<const wchar_t *>(m_output.id.utf16()), &classId);
        if (FAILED(result)
            || FAILED(CoCreateInstance(classId, nullptr, CLSCTX_INPROC_SERVER, classId,
                                       reinterpret_cast<void **>(m_driver.GetAddressOf())))) {
            *error = DsdDevice::missingText();
            return false;
        }
        if (!m_driver->init(GetDesktopWindow())) {
            *error = failure();
            return false;
        }
        if (m_output.transport == DsdTransport::Native) {
            m_isDsd = setMode(Asio::IoFormat::Dsd);
            if (!m_isDsd) {
                *error = DsdDevice::noDsdText();
                return false;
            }
        } else {
            setMode(Asio::IoFormat::Pcm);   /* Drivers without DSD refuse, and need no change */
        }
        return true;
    }

    /** Text of the driver about the last problem */
    QString failure() const
    {
        char text[256] = {};
        m_driver->getErrorMessage(text);
        return DsdDevice::failedText(QString::fromLocal8Bit(text));
    }

    int outputs() const
    {
        long inputs = 0;
        long outputs = 0;
        return m_driver->getChannels(&inputs, &outputs) == Asio::OK ? static_cast<int>(outputs) : 0;
    }

    Asio::IDriver *operator->() const { return m_driver.Get(); }

private:
    bool setMode(Asio::IoFormat::Type type)
    {
        Asio::IoFormat format = {};
        format.type = type;
        return m_driver->future(Asio::SET_IO_FORMAT, &format) == Asio::FUTURE_OK;
    }

    const DsdOutputInfo m_output;
    ComPtr<Asio::IDriver> m_driver;
    bool m_isDsd = false;
};

bool layoutOf(long type, DsdTransport transport, DsdLayout *layout)
{
    const bool isNative = (transport == DsdTransport::Native);
    switch (type) {
    case Asio::DsdInt8Msb1: *layout = DsdLayout::Bytes; return isNative;
    case Asio::DsdInt8Lsb1: *layout = DsdLayout::BytesReversed; return isNative;
    case Asio::Int24Lsb:    *layout = DsdLayout::Dop24; return !isNative;
    case Asio::Int32Lsb:    *layout = DsdLayout::Dop32; return !isNative;
    case Asio::Int32Lsb24:  *layout = DsdLayout::Dop24In32; return !isNative;
    default:                return false;
    }
}

class AsioDevice : public DsdDevice
{
public:
    explicit AsioDevice(const DsdOutputInfo &output) : m_output(output), m_driver(output) {}
    ~AsioDevice() override
    {
        if (m_hasBuffers) {
            m_driver->stop();
            m_driver->disposeBuffers();
        }
        if (s_device == this)
            s_device = nullptr;
    }

    bool start(AudioQueue &queue, const StreamFormat &format, QString *error) override;
    void setSuspended(bool suspended) override { m_feed->setSuspended(suspended); }

private:
    void fill(long index);

    static void bufferSwitch(long index, long isDirect);
    static void sampleRateChanged(double rate);
    static long message(long selector, long value, void *data, double *option);
    static void *bufferSwitchTimeInfo(void *time, long index, long isDirect);

    static std::atomic<AsioDevice *> s_device;  ///< The callbacks have no argument for it

    const ComScope m_com;                       /* First, so that it ends last */
    const DsdOutputInfo m_output;
    Driver m_driver;
    std::unique_ptr<DsdFeed> m_feed;
    QList<Asio::BufferInfo> m_buffers;
    Asio::Callbacks m_callbacks = {&bufferSwitch, &sampleRateChanged, &message, &bufferSwitchTimeInfo};
    int m_frames = 0;                           ///< Samples of the feed in a buffer
    bool m_hasBuffers = false;
    bool m_wantsReady = false;
};

std::atomic<AsioDevice *> AsioDevice::s_device{nullptr};

bool AsioDevice::start(AudioQueue &queue, const StreamFormat &format, QString *error)
{
    if (!m_driver.open(error))
        return false;

    const double rate = driverRate(m_output.transport, format.sampleRate);
    if (m_driver->canSampleRate(rate) != Asio::OK || m_driver->setSampleRate(rate) != Asio::OK) {
        *error = noDsdText();
        return false;
    }

    int channels = 0;
    for (const int count : Channels::deviceCounts(format.channels)) {
        if (channels == 0 && count <= m_driver.outputs())
            channels = count;
    }
    long minSize = 0;
    long maxSize = 0;
    long size = 0;
    long granularity = 0;
    Asio::ChannelInfo info = {};
    DsdLayout layout;
    /* In DSD mode, sizes are in single bits */
    const int samplesPerFrame = m_output.transport == DsdTransport::Native ? 8 : 1;
    if (channels == 0 || m_driver->getChannelInfo(&info) != Asio::OK
        || !layoutOf(info.type, m_output.transport, &layout)
        || m_driver->getBufferSize(&minSize, &maxSize, &size, &granularity) != Asio::OK
        || size <= 0 || size % samplesPerFrame != 0) {
        *error = noDsdText();
        return false;
    }
    m_frames = static_cast<int>(size) / samplesPerFrame;
    m_feed = std::make_unique<DsdFeed>(
        queue, format, layout, Channels::route(format.channels, Channels::usualSpeakers(channels)));

    for (int i = 0; i < channels; ++i)
        m_buffers << Asio::BufferInfo{0, i, {nullptr, nullptr}};
    s_device = this;
    if (m_driver->createBuffers(m_buffers.data(), channels, size, &m_callbacks) != Asio::OK) {
        *error = m_driver.failure();
        return false;
    }
    m_hasBuffers = true;
    m_wantsReady = m_driver->outputReady() == Asio::OK;

    long inputLatency = 0;
    long latency = 0;
    if (m_driver->getLatencies(&inputLatency, &latency) != Asio::OK || latency < size)
        latency = 2 * size;
    m_feed->setDelay(latency / samplesPerFrame);

    /* The driver plays the second buffer first, and asks for the first one meanwhile */
    m_feed->setSuspended(true);
    fill(0);
    m_feed->setSuspended(false);
    fill(1);
    if (m_driver->start() != Asio::OK) {
        *error = m_driver.failure();
        return false;
    }
    return true;
}

void AsioDevice::fill(long index)
{
    uchar *buffers[8];
    for (int i = 0; i < m_buffers.size(); ++i)
        buffers[i] = static_cast<uchar *>(m_buffers.at(i).buffers[index]);
    m_feed->read(buffers, m_feed->sampleBytes(), m_frames);
}

void AsioDevice::bufferSwitch(long index, long /*isDirect*/)
{
    AsioDevice *device = s_device;
    if (!device)
        return;
    device->fill(index);
    if (device->m_wantsReady)
        device->m_driver->outputReady();
}

void *AsioDevice::bufferSwitchTimeInfo(void * /*time*/, long index, long isDirect)
{
    bufferSwitch(index, isDirect);
    return nullptr;
}

void AsioDevice::sampleRateChanged(double /*rate*/)
{
}

long AsioDevice::message(long selector, long value, void * /*data*/, double * /*option*/)
{
    switch (selector) {
    case Asio::SELECTOR_SUPPORTED:
        return value == Asio::ENGINE_VERSION || value == Asio::RESET_REQUEST;
    case Asio::ENGINE_VERSION:
        return 2;
    case Asio::RESET_REQUEST:   /* After a change of its settings, or without the DAC */
        if (AsioDevice *device = s_device)
            device->onFailure(stoppedText());
        return 1;
    default:
        return 0;
    }
}

/** The drivers are not loaded for the list, so it has those too that cannot play DSD */
QList<DsdOutputInfo> list()
{
    QSettings drivers(QStringLiteral("HKEY_LOCAL_MACHINE\\SOFTWARE\\ASIO"), QSettings::NativeFormat);
    QList<DsdOutputInfo> outputs;
    for (const QString &name : drivers.childGroups()) {
        const QString id = drivers.value(name + QStringLiteral("/CLSID")).toString();
        if (id.isEmpty())
            continue;
        for (const DsdTransport transport : {DsdTransport::Native, DsdTransport::Dop})
            outputs << DsdOutputInfo{&asioBackend, id, QStringLiteral("ASIO: ") + name, transport};
    }
    return outputs;
}

DsdSupport probe(const DsdOutputInfo &output)
{
    const ComScope com;
    DsdSupport support;
    Driver driver(output);
    if (!driver.open(&support.error))
        return support;
    for (const int rate : DsdDevice::sampleRates()) {
        if (driver->canSampleRate(driverRate(output.transport, rate)) == Asio::OK)
            support.sampleRates << rate;
    }
    support.channels = driver.outputs() >= 6 ? 6 : 2;
    if (support.sampleRates.isEmpty() || driver.outputs() < 2)
        return {{}, 0, DsdDevice::noDsdText()};
    return support;
}

std::unique_ptr<DsdDevice> create(const DsdOutputInfo &output)
{
    return std::make_unique<AsioDevice>(output);
}

} // namespace

const DsdBackend asioBackend{list, probe, create};
