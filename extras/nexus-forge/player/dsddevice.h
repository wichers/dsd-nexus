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

#ifndef PLAYER_DSDDEVICE_H
#define PLAYER_DSDDEVICE_H

#include <QCoreApplication>
#include <QList>
#include <QString>

#include <functional>
#include <memory>

#include "audioqueue.h"
#include "streamformat.h"

struct DsdBackend;

enum class DsdTransport {
    Native,
    Dop                             ///< DSD over PCM
};

/** @brief A sound device that takes DSD without conversion, and the way to send it */
struct DsdOutputInfo {
    const DsdBackend *backend = nullptr;
    QString id;                     ///< For the backend; does not change while the device is there
    QString name;
    DsdTransport transport = DsdTransport::Native;

    bool isNull() const { return !backend; }
    bool operator==(const DsdOutputInfo &other) const
    {
        return backend == other.backend && id == other.id && transport == other.transport;
    }
    bool operator!=(const DsdOutputInfo &other) const { return !(*this == other); }
};

/** @brief DSD sample rates that a device can play. Some have fewer for more channels. */
struct DsdSupport {
    QList<int> sampleRates;         ///< Of stereo
    QList<int> multichannelRates;   ///< Of more channels, up to 5.1
    QString error;                  ///< Why there are no sample rates

    bool canPlay(int sampleRate, int channels) const
    {
        return (channels <= 2 ? sampleRates : multichannelRates).contains(sampleRate);
    }
    bool operator==(const DsdSupport &other) const
    {
        return sampleRates == other.sampleRates && multichannelRates == other.multichannelRates
            && error == other.error;
    }
};

/**
 * @brief Connection with a sound device that nobody else can use at the same time
 *
 * Belongs to one thread. The end of the object gives the device back.
 */
class DsdDevice
{
    Q_DECLARE_TR_FUNCTIONS(DsdDevice)

public:
    virtual ~DsdDevice() = default;

    /** @brief Play what is in the queue from now on. Called once. */
    virtual bool start(AudioQueue &queue, const StreamFormat &format, QString *error) = 0;
    /** @brief Play silence, and leave the queue as it is */
    virtual void setSuspended(bool suspended) = 0;

    /** @brief Called on any thread when the device stops working. Set it before start(). */
    std::function<void(const QString &message)> onFailure;
    /**
     * @brief Called on any thread when only a new DsdDevice can go on. Set it before start().
     *
     * The call can come from inside this object, so do not delete it there.
     */
    std::function<void()> onReset;

    /** @brief All DSD sample rates that are worth asking a device for */
    static QList<int> sampleRates();
    /** @brief Ask for each sample rate, with 2 and with 6 channels */
    static DsdSupport supportOf(const std::function<bool(int sampleRate, int channels)> &canPlay);

    /* Messages that all backends need */
    static QString noDsdText() { return tr("This sound device cannot play DSD in this way."); }
    static QString inUseText() { return tr("Another program uses the sound device."); }
    static QString missingText() { return tr("The sound device is not there."); }
    static QString stoppedText() { return tr("The sound device stopped working."); }
    static QString failedText(const QString &detail)
    {
        return tr("The sound device cannot be opened: %1").arg(detail);
    }
};

/** @brief Interface of the system to its sound devices */
struct DsdBackend {
    const char *name;               ///< In the settings of the user, so it never changes
    /**
     * @brief Outputs that are there now
     *
     * Whether a DAC understands DSD over PCM is unknown to a computer. It is offered for each device
     * that plays PCM at the rate it needs.
     */
    QList<DsdOutputInfo> (*list)();
    /** @brief What the device can play. Waits until it is free. */
    DsdSupport (*probe)(const DsdOutputInfo &output);
    std::unique_ptr<DsdDevice> (*create)(const DsdOutputInfo &output);

    /** @brief Those of this system */
    static QList<const DsdBackend *> all();
};

/* Each one is only there on its own system */
extern const DsdBackend alsaBackend;
extern const DsdBackend wasapiBackend;
extern const DsdBackend asioBackend;
extern const DsdBackend coreAudioBackend;

#endif // PLAYER_DSDDEVICE_H
