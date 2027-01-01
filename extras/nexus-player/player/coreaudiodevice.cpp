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
#include "dsddevice.h"
#include "dsdfeed.h"

#include <QElapsedTimer>
#include <QThread>

#include <CoreAudio/CoreAudio.h>

#include <cstring>
#include <unistd.h>

/* macOS has no native DSD, so there is only DSD over PCM here. The device has to belong to this
   program (hog mode), because the mixer of the system changes the samples. */

namespace {

constexpr int TIMEOUT_MS = 3000;            /* A DAC takes a while to change its sample rate */
constexpr int RETRY_MS = 20;
constexpr int SETTLE_MS = 300;              /* Some DACs are silent for a moment after the change */
constexpr UInt32 BUFFER_FRAMES = 4096;

AudioObjectPropertyAddress addressOf(AudioObjectPropertySelector selector,
                                     AudioObjectPropertyScope scope = kAudioObjectPropertyScopeGlobal)
{
    return {selector, scope, 0};            /* 0 is the main element, whose name depends on the SDK */
}

template <typename T>
bool get(AudioObjectID object, const AudioObjectPropertyAddress &address, T *value)
{
    UInt32 size = sizeof(T);
    return AudioObjectGetPropertyData(object, &address, 0, nullptr, &size, value) == noErr
        && size == sizeof(T);
}

template <typename T>
bool set(AudioObjectID object, const AudioObjectPropertyAddress &address, const T &value)
{
    return AudioObjectSetPropertyData(object, &address, 0, nullptr, sizeof(T), &value) == noErr;
}

template <typename T>
QList<T> getList(AudioObjectID object, const AudioObjectPropertyAddress &address)
{
    UInt32 size = 0;
    if (AudioObjectGetPropertyDataSize(object, &address, 0, nullptr, &size) != noErr)
        return {};
    QList<T> values(static_cast<qsizetype>(size / sizeof(T)));
    if (AudioObjectGetPropertyData(object, &address, 0, nullptr, &size, values.data()) != noErr)
        return {};
    values.resize(static_cast<qsizetype>(size / sizeof(T)));
    return values;
}

QString getText(AudioObjectID object, AudioObjectPropertySelector selector)
{
    CFStringRef text = nullptr;
    if (!get(object, addressOf(selector), &text) || !text)
        return QString();
    const QString result = QString::fromCFString(text);
    CFRelease(text);
    return result;
}

QList<AudioObjectID> allDevices()
{
    return getList<AudioObjectID>(kAudioObjectSystemObject, addressOf(kAudioHardwarePropertyDevices));
}

/** The first output stream of a device, or 0. DACs have one. */
AudioStreamID streamOf(AudioObjectID device)
{
    return getList<AudioStreamID>(device, addressOf(kAudioDevicePropertyStreams,
                                                    kAudioObjectPropertyScopeOutput)).value(0);
}

AudioObjectID findDevice(const QString &id)
{
    for (const AudioObjectID device : allDevices()) {
        if (getText(device, kAudioDevicePropertyDeviceUID) == id)
            return device;
    }
    return 0;
}

/**
 * Best format of the hardware for DSD over PCM
 * @return false if there is none
 */
bool chooseFormat(AudioStreamID stream, int dsdRate, int channels, AudioStreamBasicDescription *chosen)
{
    const double rate = DsdFeed::deviceRate(dsdRate, DsdLayout::Dop32);
    const QList<int> counts = Channels::deviceCounts(channels);
    int bestScore = 0;
    for (const AudioStreamRangedDescription &available : getList<AudioStreamRangedDescription>(
             stream, addressOf(kAudioStreamPropertyAvailablePhysicalFormats))) {
        const AudioStreamBasicDescription &format = available.mFormat;
        const auto place = counts.indexOf(static_cast<int>(format.mChannelsPerFrame));
        if (format.mFormatID != kAudioFormatLinearPCM || !(format.mFormatFlags & kAudioFormatFlagIsSignedInteger)
            || format.mBitsPerChannel < 24 || place < 0 || rate < available.mSampleRateRange.mMinimum
            || rate > available.mSampleRateRange.mMaximum)
            continue;
        /* Fewest channels first, then those that no other program can mix into */
        const int score = 2 * static_cast<int>(counts.size() - place)
            + ((format.mFormatFlags & kAudioFormatFlagIsNonMixable) ? 1 : 0);
        if (score > bestScore) {
            bestScore = score;
            *chosen = format;
            chosen->mSampleRate = rate;
        }
    }
    return bestScore > 0;
}

/** Layout of the samples that the system wants from a program */
bool layoutOf(const AudioStreamBasicDescription &format, DsdLayout *layout)
{
    if (format.mFormatID != kAudioFormatLinearPCM || format.mChannelsPerFrame == 0
        || (format.mFormatFlags & (kAudioFormatFlagIsBigEndian | kAudioFormatFlagIsNonInterleaved)))
        return false;
    const UInt32 bytes = format.mBytesPerFrame / format.mChannelsPerFrame;
    if (format.mFormatFlags & kAudioFormatFlagIsFloat) {
        *layout = DsdLayout::DopFloat;
        return bytes == 4 && format.mBitsPerChannel == 32;
    }
    if (bytes == 3)
        *layout = DsdLayout::Dop24;
    else if (format.mBitsPerChannel == 32 || (format.mFormatFlags & kAudioFormatFlagIsAlignedHigh))
        *layout = DsdLayout::Dop32;
    else
        *layout = DsdLayout::Dop24In32;
    return (bytes == 3 || bytes == 4) && format.mBitsPerChannel >= 24;
}

class CoreAudioDevice : public DsdDevice
{
public:
    explicit CoreAudioDevice(const DsdOutputInfo &output) : m_output(output) {}
    ~CoreAudioDevice() override;

    bool start(AudioQueue &queue, const StreamFormat &format, QString *error) override;
    void setSuspended(bool suspended) override { m_feed->setSuspended(suspended); }

private:
    bool takeDevice();
    bool setPhysicalFormat(const AudioStreamBasicDescription &format);
    void setDelay();
    static OSStatus fill(AudioObjectID device, const AudioTimeStamp *now, const AudioBufferList *input,
                         const AudioTimeStamp *inputTime, AudioBufferList *output,
                         const AudioTimeStamp *outputTime, void *self);
    static OSStatus deviceChanged(AudioObjectID device, UInt32 count,
                                  const AudioObjectPropertyAddress *addresses, void *self);

    const DsdOutputInfo m_output;
    AudioObjectID m_device = 0;
    AudioStreamID m_stream = 0;
    AudioStreamBasicDescription m_oldFormat = {};
    AudioDeviceIOProcID m_callback = nullptr;
    std::unique_ptr<DsdFeed> m_feed;
    bool m_isTaken = false;
    bool m_isWatched = false;
};

CoreAudioDevice::~CoreAudioDevice()
{
    if (m_isWatched) {
        const AudioObjectPropertyAddress alive = addressOf(kAudioDevicePropertyDeviceIsAlive);
        AudioObjectRemovePropertyListener(m_device, &alive, &deviceChanged, this);
    }
    if (m_callback) {
        AudioDeviceStop(m_device, m_callback);
        AudioDeviceDestroyIOProcID(m_device, m_callback);
    }
    if (!m_isTaken)
        return;
    if (m_oldFormat.mSampleRate > 0)
        set(m_stream, addressOf(kAudioStreamPropertyPhysicalFormat), m_oldFormat);
    set(m_device, addressOf(kAudioDevicePropertyHogMode), pid_t(-1));
}

bool CoreAudioDevice::takeDevice()
{
    const AudioObjectPropertyAddress hogMode = addressOf(kAudioDevicePropertyHogMode);
    pid_t owner = -1;
    get(m_device, hogMode, &owner);
    /* The system ignores the value: asking for a device that this program has already would release it */
    if (owner == -1 && set(m_device, hogMode, getpid()))
        get(m_device, hogMode, &owner);
    m_isTaken = owner == getpid();
    if (m_isTaken)
        set(m_device, addressOf(kAudioDevicePropertySupportsMixing), UInt32(0));    /* Not all have it */
    return m_isTaken;
}

/** The hardware follows a while after the call */
bool CoreAudioDevice::setPhysicalFormat(const AudioStreamBasicDescription &format)
{
    const AudioObjectPropertyAddress address = addressOf(kAudioStreamPropertyPhysicalFormat);
    if (!set(m_stream, address, format))
        return false;
    QElapsedTimer timer;
    timer.start();
    AudioStreamBasicDescription current = {};
    while (!get(m_stream, address, &current) || current.mSampleRate != format.mSampleRate
           || current.mBitsPerChannel != format.mBitsPerChannel
           || current.mChannelsPerFrame != format.mChannelsPerFrame) {
        if (timer.elapsed() > TIMEOUT_MS)
            return false;
        QThread::msleep(RETRY_MS);
    }
    if (format.mSampleRate != m_oldFormat.mSampleRate)
        QThread::msleep(SETTLE_MS);
    return true;
}

bool CoreAudioDevice::start(AudioQueue &queue, const StreamFormat &format, QString *error)
{
    m_device = findDevice(m_output.id);
    m_stream = m_device ? streamOf(m_device) : 0;
    if (!m_stream) {
        *error = missingText();
        return false;
    }
    if (!takeDevice()) {
        *error = inUseText();
        return false;
    }

    AudioStreamBasicDescription physical = {};
    AudioStreamBasicDescription samples = {};
    get(m_stream, addressOf(kAudioStreamPropertyPhysicalFormat), &m_oldFormat);
    if (!chooseFormat(m_stream, format.sampleRate, format.channels, &physical)
        || !setPhysicalFormat(physical)) {
        *error = noDsdText();
        return false;
    }
    /* Without this the system takes floats, and turns them into the same integers */
    const AudioObjectPropertyAddress virtualFormat = addressOf(kAudioStreamPropertyVirtualFormat);
    if (physical.mFormatFlags & kAudioFormatFlagIsNonMixable)
        set(m_stream, virtualFormat, physical);

    DsdLayout layout;
    QList<int> route;
    if (get(m_stream, virtualFormat, &samples) && samples.mSampleRate == physical.mSampleRate
        && layoutOf(samples, &layout)) {
        route = Channels::route(format.channels,
                                Channels::usualSpeakers(static_cast<int>(samples.mChannelsPerFrame)));
    }
    if (route.isEmpty()) {
        *error = noDsdText();
        return false;
    }
    m_feed = std::make_unique<DsdFeed>(queue, format, layout, route);

    set(m_device, addressOf(kAudioDevicePropertyBufferFrameSize), BUFFER_FRAMES);
    setDelay();

    const AudioObjectPropertyAddress alive = addressOf(kAudioDevicePropertyDeviceIsAlive);
    m_isWatched = AudioObjectAddPropertyListener(m_device, &alive, &deviceChanged, this) == noErr;
    OSStatus result = AudioDeviceCreateIOProcID(m_device, &fill, this, &m_callback);
    if (result == noErr)
        result = AudioDeviceStart(m_device, m_callback);
    if (result != noErr) {
        *error = failedText(QString::number(result));
        return false;
    }
    return true;
}

void CoreAudioDevice::setDelay()
{
    UInt32 buffer = BUFFER_FRAMES;
    UInt32 latency = 0;
    UInt32 streamLatency = 0;
    UInt32 safetyOffset = 0;
    get(m_device, addressOf(kAudioDevicePropertyBufferFrameSize), &buffer);
    get(m_device, addressOf(kAudioDevicePropertyLatency, kAudioObjectPropertyScopeOutput), &latency);
    get(m_stream, addressOf(kAudioStreamPropertyLatency), &streamLatency);
    get(m_device, addressOf(kAudioDevicePropertySafetyOffset, kAudioObjectPropertyScopeOutput), &safetyOffset);
    m_feed->setDelay(static_cast<qint64>(buffer) + latency + streamLatency + safetyOffset);
}

OSStatus CoreAudioDevice::fill(AudioObjectID /*device*/, const AudioTimeStamp * /*now*/,
                               const AudioBufferList * /*input*/, const AudioTimeStamp * /*inputTime*/,
                               AudioBufferList *output, const AudioTimeStamp * /*outputTime*/, void *self)
{
    DsdFeed &feed = *static_cast<CoreAudioDevice *>(self)->m_feed;
    for (UInt32 i = 0; i < output->mNumberBuffers; ++i) {
        const AudioBuffer &buffer = output->mBuffers[i];
        if (i == 0)
            feed.read(buffer.mData, static_cast<int>(buffer.mDataByteSize) / feed.frameBytes());
        else    /* Other streams of the device */
            std::memset(buffer.mData, 0, buffer.mDataByteSize);
    }
    return noErr;
}

OSStatus CoreAudioDevice::deviceChanged(AudioObjectID device, UInt32 /*count*/,
                                        const AudioObjectPropertyAddress * /*addresses*/, void *self)
{
    UInt32 isAlive = 0;
    if (!get(device, addressOf(kAudioDevicePropertyDeviceIsAlive), &isAlive) || !isAlive)
        static_cast<CoreAudioDevice *>(self)->onFailure(stoppedText());
    return noErr;
}

DsdSupport supportOf(AudioStreamID stream)
{
    return DsdDevice::supportOf([&](int rate, int channels) {
        AudioStreamBasicDescription format;
        return chooseFormat(stream, rate, channels, &format);
    });
}

QList<DsdOutputInfo> list()
{
    QList<DsdOutputInfo> outputs;
    for (const AudioObjectID device : allDevices()) {
        const AudioStreamID stream = streamOf(device);
        if (stream && !supportOf(stream).sampleRates.isEmpty()) {
            outputs << DsdOutputInfo{&coreAudioBackend, getText(device, kAudioDevicePropertyDeviceUID),
                                     getText(device, kAudioObjectPropertyName), DsdTransport::Dop};
        }
    }
    return outputs;
}

DsdSupport probe(const DsdOutputInfo &output)
{
    const AudioObjectID device = findDevice(output.id);
    const AudioStreamID stream = device ? streamOf(device) : 0;
    if (!stream)
        return {{}, {}, DsdDevice::missingText()};
    return supportOf(stream);
}

std::unique_ptr<DsdDevice> create(const DsdOutputInfo &output)
{
    return std::make_unique<CoreAudioDevice>(output);
}

} // namespace

const DsdBackend coreAudioBackend{"coreaudio", list, probe, create};
