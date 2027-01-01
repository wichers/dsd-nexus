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
#include "comscope.h"
#include "dsddevice.h"
#include "dsdfeed.h"

#include <QThread>

#include <audioclient.h>
#include <avrt.h>
#include <mmdeviceapi.h>
#include <mmreg.h>
#include <propidl.h>
#include <wrl/client.h>

/* Windows has no native DSD, so there is only DSD over PCM here. It needs the exclusive mode: the
   mixer of Windows changes the samples. */

using Microsoft::WRL::ComPtr;

namespace {

constexpr REFERENCE_TIME PERIOD = 300000;       /* In units of 100 ns */
constexpr DWORD TIMEOUT_MS = 2000;
constexpr HRESULT NOT_FOUND = __HRESULT_FROM_WIN32(ERROR_NOT_FOUND);

/* Not declared in the same way by all compilers */
constexpr GUID SUBTYPE_PCM = {0x00000001, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
constexpr PROPERTYKEY FRIENDLY_NAME = {
    {0xa45c254e, 0xdf1c, 0x4efd, {0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0}}, 14};

struct Format {
    WAVEFORMATEXTENSIBLE wave;
    DsdLayout layout;
};

/** All formats in which a device could play the source, best one first */
QList<Format> formatsOf(int dsdRate, int channels)
{
    struct Sample {
        WORD bits;
        WORD validBits;
        DsdLayout layout;
    };
    QList<Format> formats;
    for (const Sample &sample : {Sample{32, 24, DsdLayout::Dop32}, Sample{24, 24, DsdLayout::Dop24},
                                 Sample{32, 32, DsdLayout::Dop32}}) {
        for (const int count : Channels::deviceCounts(channels)) {
            /* The surround speakers can have their place at the sides or at the back */
            const QList<DWORD> masks = count == 2   ? QList<DWORD>{0x003}
                                       : count == 6 ? QList<DWORD>{0x60F, 0x03F}
                                                    : QList<DWORD>{0x63F, 0x0FF};
            for (const DWORD mask : masks) {
                Format format = {};
                WAVEFORMATEX &wave = format.wave.Format;
                wave.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
                wave.nChannels = static_cast<WORD>(count);
                wave.nSamplesPerSec = static_cast<DWORD>(DsdFeed::deviceRate(dsdRate, sample.layout));
                wave.wBitsPerSample = sample.bits;
                wave.nBlockAlign = static_cast<WORD>(count * sample.bits / 8);
                wave.nAvgBytesPerSec = wave.nSamplesPerSec * wave.nBlockAlign;
                wave.cbSize = sizeof(format.wave) - sizeof(wave);
                format.wave.Samples.wValidBitsPerSample = sample.validBits;
                format.wave.dwChannelMask = mask;
                format.wave.SubFormat = SUBTYPE_PCM;
                format.layout = sample.layout;
                formats << format;
            }
        }
    }
    return formats;
}

/** Qt has the speakers in the order of the bits of Windows, and none for 0 */
QList<Channels::Speaker> speakersOf(DWORD mask)
{
    QList<Channels::Speaker> speakers;
    for (int bit = 0; bit < 32; ++bit) {
        if (mask & (1u << bit))
            speakers << static_cast<Channels::Speaker>(bit + 1);
    }
    return speakers;
}

QString textOf(HRESULT result)
{
    switch (result) {
    case AUDCLNT_E_DEVICE_IN_USE:
        return DsdDevice::inUseText();
    case AUDCLNT_E_DEVICE_INVALIDATED:
    case NOT_FOUND:
        return DsdDevice::missingText();
    case AUDCLNT_E_UNSUPPORTED_FORMAT:
        return DsdDevice::noDsdText();
    case AUDCLNT_E_EXCLUSIVE_MODE_NOT_ALLOWED:
        return DsdDevice::tr("The settings of Windows do not allow a program to have this sound "
                             "device for itself.");
    default:
        return DsdDevice::failedText(QStringLiteral("0x%1").arg(static_cast<quint32>(result), 8, 16,
                                                               QLatin1Char('0')));
    }
}

HRESULT createEnumerator(ComPtr<IMMDeviceEnumerator> &enumerator)
{
    return CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator));
}

HRESULT activate(IMMDevice *device, ComPtr<IAudioClient> &client)
{
    client.Reset();
    return device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                            reinterpret_cast<void **>(client.GetAddressOf()));
}

HRESULT openDevice(const QString &id, ComPtr<IMMDevice> &device, ComPtr<IAudioClient> &client)
{
    ComPtr<IMMDeviceEnumerator> enumerator;
    HRESULT result = createEnumerator(enumerator);
    if (SUCCEEDED(result))
        result = enumerator->GetDevice(reinterpret_cast<const wchar_t *>(id.utf16()), &device);
    if (SUCCEEDED(result))
        result = activate(device.Get(), client);
    return result;
}

HRESULT chooseFormat(IAudioClient *client, int dsdRate, int channels, Format *chosen)
{
    HRESULT result = AUDCLNT_E_UNSUPPORTED_FORMAT;
    for (const Format &format : formatsOf(dsdRate, channels)) {
        result = client->IsFormatSupported(AUDCLNT_SHAREMODE_EXCLUSIVE, &format.wave.Format, nullptr);
        if (result == S_OK) {
            *chosen = format;
            return result;
        }
        if (result == AUDCLNT_E_DEVICE_IN_USE || result == AUDCLNT_E_DEVICE_INVALIDATED
            || result == AUDCLNT_E_EXCLUSIVE_MODE_NOT_ALLOWED)
            return result;
    }
    return AUDCLNT_E_UNSUPPORTED_FORMAT;
}

DsdSupport supportOf(IAudioClient *client)
{
    HRESULT problem = AUDCLNT_E_UNSUPPORTED_FORMAT;
    DsdSupport support = DsdDevice::supportOf([&](int rate, int channels) {
        Format format;
        const HRESULT result = chooseFormat(client, rate, channels, &format);
        if (result != S_OK && result != AUDCLNT_E_UNSUPPORTED_FORMAT)
            problem = result;
        return result == S_OK;
    });
    if (support.sampleRates.isEmpty())
        support.error = textOf(problem);
    return support;
}

class WasapiDevice : public DsdDevice
{
public:
    explicit WasapiDevice(const DsdOutputInfo &output) : m_output(output) {}
    ~WasapiDevice() override
    {
        m_isStopping = true;
        if (m_thread)
            m_thread->wait();
        if (m_client)
            m_client->Stop();
        if (m_event)
            CloseHandle(m_event);
    }

    bool start(AudioQueue &queue, const StreamFormat &format, QString *error) override;
    void setSuspended(bool suspended) override { m_feed->setSuspended(suspended); }

private:
    HRESULT open(const StreamFormat &format, Format *chosen);
    HRESULT fill();
    void run();

    const ComScope m_com;               /* First, so that it ends last */
    const DsdOutputInfo m_output;
    ComPtr<IAudioClient> m_client;
    ComPtr<IAudioRenderClient> m_render;
    HANDLE m_event = nullptr;           ///< The device wants a buffer
    UINT32 m_bufferFrames = 0;
    std::unique_ptr<DsdFeed> m_feed;
    std::unique_ptr<QThread> m_thread;
    std::atomic<bool> m_isStopping{false};
};

HRESULT WasapiDevice::open(const StreamFormat &format, Format *chosen)
{
    ComPtr<IMMDevice> device;
    HRESULT result = openDevice(m_output.id, device, m_client);
    if (SUCCEEDED(result))
        result = chooseFormat(m_client.Get(), format.sampleRate, format.channels, chosen);
    if (FAILED(result))
        return result;

    const WAVEFORMATEX *wave = &chosen->wave.Format;
    const auto initialize = [&](REFERENCE_TIME period) {
        return m_client->Initialize(AUDCLNT_SHAREMODE_EXCLUSIVE, AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
                                    period, period, wave, nullptr);
    };
    result = initialize(PERIOD);
    if (result == AUDCLNT_E_BUFFER_SIZE_NOT_ALIGNED) {
        /* The client tells the next size that fits, and cannot be used again */
        result = m_client->GetBufferSize(&m_bufferFrames);
        if (SUCCEEDED(result))
            result = activate(device.Get(), m_client);
        if (SUCCEEDED(result)) {
            const double period = 1e7 * m_bufferFrames / wave->nSamplesPerSec;
            result = initialize(static_cast<REFERENCE_TIME>(period + 0.5));
        }
    }
    if (SUCCEEDED(result))
        result = m_client->GetBufferSize(&m_bufferFrames);
    if (SUCCEEDED(result))
        result = m_client->SetEventHandle(m_event);
    if (SUCCEEDED(result))
        result = m_client->GetService(IID_PPV_ARGS(&m_render));
    return result;
}

bool WasapiDevice::start(AudioQueue &queue, const StreamFormat &format, QString *error)
{
    m_event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    Format chosen;
    HRESULT result = open(format, &chosen);
    if (SUCCEEDED(result)) {
        const QList<int> route = Channels::route(format.channels, speakersOf(chosen.wave.dwChannelMask));
        m_feed = std::make_unique<DsdFeed>(queue, format, chosen.layout, route);
        m_feed->setDelay(2 * static_cast<qint64>(m_bufferFrames));  /* One plays while one is filled */
        result = fill();
    }
    if (SUCCEEDED(result))
        result = m_client->Start();
    if (FAILED(result)) {
        *error = textOf(result);
        return false;
    }
    m_thread.reset(QThread::create([this] { run(); }));
    m_thread->start(QThread::TimeCriticalPriority);
    return true;
}

HRESULT WasapiDevice::fill()
{
    BYTE *buffer = nullptr;
    HRESULT result = m_render->GetBuffer(m_bufferFrames, &buffer);
    if (SUCCEEDED(result)) {
        m_feed->read(buffer, static_cast<int>(m_bufferFrames));
        result = m_render->ReleaseBuffer(m_bufferFrames, 0);
    }
    return result;
}

void WasapiDevice::run()
{
    const ComScope com;
    DWORD task = 0;
    const HANDLE priority = AvSetMmThreadCharacteristicsW(L"Pro Audio", &task);
    while (!m_isStopping) {
        if (WaitForSingleObject(m_event, TIMEOUT_MS) != WAIT_OBJECT_0 || FAILED(fill())) {
            onFailure(stoppedText());
            break;
        }
    }
    if (priority)
        AvRevertMmThreadCharacteristics(priority);
}

QString nameOf(IMMDevice *device)
{
    ComPtr<IPropertyStore> properties;
    PROPVARIANT value;
    PropVariantInit(&value);
    QString name;
    if (SUCCEEDED(device->OpenPropertyStore(STGM_READ, &properties))
        && SUCCEEDED(properties->GetValue(FRIENDLY_NAME, &value)) && value.vt == VT_LPWSTR)
        name = QString::fromWCharArray(value.pwszVal);
    PropVariantClear(&value);
    return name;
}

QList<DsdOutputInfo> list()
{
    const ComScope com;
    QList<DsdOutputInfo> outputs;
    ComPtr<IMMDeviceEnumerator> enumerator;
    ComPtr<IMMDeviceCollection> devices;
    UINT count = 0;
    if (FAILED(createEnumerator(enumerator))
        || FAILED(enumerator->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &devices))
        || FAILED(devices->GetCount(&count)))
        return outputs;

    for (UINT i = 0; i < count; ++i) {
        ComPtr<IMMDevice> device;
        ComPtr<IAudioClient> client;
        LPWSTR id = nullptr;
        if (FAILED(devices->Item(i, &device)) || FAILED(activate(device.Get(), client))
            || FAILED(device->GetId(&id)))
            continue;
        Format format;
        for (const int rate : DsdDevice::sampleRates()) {
            const HRESULT result = chooseFormat(client.Get(), rate, 2, &format);
            /* For the last two, playing on it tells what is in the way */
            if (result == S_OK || result == AUDCLNT_E_DEVICE_IN_USE
                || result == AUDCLNT_E_EXCLUSIVE_MODE_NOT_ALLOWED) {
                outputs << DsdOutputInfo{&wasapiBackend, QString::fromWCharArray(id),
                                         nameOf(device.Get()), DsdTransport::Dop};
                break;
            }
        }
        CoTaskMemFree(id);
    }
    return outputs;
}

DsdSupport probe(const DsdOutputInfo &output)
{
    const ComScope com;
    ComPtr<IMMDevice> device;
    ComPtr<IAudioClient> client;
    const HRESULT result = openDevice(output.id, device, client);
    if (FAILED(result))
        return {{}, {}, textOf(result)};
    return supportOf(client.Get());
}

std::unique_ptr<DsdDevice> create(const DsdOutputInfo &output)
{
    return std::make_unique<WasapiDevice>(output);
}

} // namespace

const DsdBackend wasapiBackend{"wasapi", list, probe, create};
