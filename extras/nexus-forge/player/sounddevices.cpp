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

#include "sounddevices.h"
#include "services/formatting.h"

#include <QLocale>
#include <QSettings>

namespace {

/** @return null if none was saved, or one of another system */
DsdOutputInfo savedDsdOutput(const QSettings &settings)
{
    const QString backendName = settings.value(QStringLiteral("dsdOutput/backend")).toString();
    for (const DsdBackend *backend : DsdBackend::all()) {
        if (backendName == QLatin1String(backend->name)) {
            const bool isDop = settings.value(QStringLiteral("dsdOutput/dop")).toBool();
            return {backend, settings.value(QStringLiteral("dsdOutput/id")).toString(),
                    settings.value(QStringLiteral("dsdOutput/name")).toString(),
                    isDop ? DsdTransport::Dop : DsdTransport::Native};
        }
    }
    return {};
}

void saveDsdOutput(QSettings &settings, const DsdOutputInfo &output)
{
    settings.remove(QStringLiteral("dsdOutput"));
    if (output.isNull())
        return;
    settings.setValue(QStringLiteral("dsdOutput/backend"), QLatin1String(output.backend->name));
    settings.setValue(QStringLiteral("dsdOutput/id"), output.id);
    settings.setValue(QStringLiteral("dsdOutput/name"), output.name);
    settings.setValue(QStringLiteral("dsdOutput/dop"), output.transport == DsdTransport::Dop);
}

} // namespace

SoundDevices::SoundDevices(Player &player, QSettings &settings, QObject *parent)
    : QObject(parent)
    , m_player(player)
    , m_settings(settings)
    , m_usedDevice(QMediaDevices::defaultAudioOutput())
{
    connect(&m_devices, &QMediaDevices::audioOutputsChanged, this, &SoundDevices::updateDevices);

    m_dsdOutput = savedDsdOutput(m_settings);
    if (!m_dsdOutput.isNull()) {
        m_dsdOutputs << m_dsdOutput;
        m_player.setDsdOutput(m_dsdOutput);
    }
}

QStringList SoundDevices::audioDevices() const
{
    QStringList names;
    for (const QAudioDevice &device : QMediaDevices::audioOutputs())
        names << device.description();
    return names;
}

int SoundDevices::audioDeviceIndex() const
{
    const QList<QAudioDevice> devices = QMediaDevices::audioOutputs();
    for (int i = 0; i < devices.size(); ++i) {
        if (devices.at(i).id() == m_device)
            return i;
    }
    return -1;
}

void SoundDevices::setAudioDevice(int index)
{
    m_device = QMediaDevices::audioOutputs().value(index).id();
    updateDevices();
}

/** Use the chosen device while it is there, and the default one otherwise */
void SoundDevices::updateDevices()
{
    const int index = audioDeviceIndex();
    const QAudioDevice chosen = QMediaDevices::audioOutputs().value(index);
    const QAudioDevice device = chosen.isNull() ? QMediaDevices::defaultAudioOutput() : chosen;
    if (device != m_usedDevice) {
        m_usedDevice = device;
        m_player.setDevice(chosen);
    }
    emit audioDevicesChanged();
}

QStringList SoundDevices::dsdOutputs() const
{
    QStringList names;
    for (const DsdOutputInfo &output : m_dsdOutputs) {
        names << (output.transport == DsdTransport::Dop ? tr("%1 – DoP") : tr("%1 – native DSD"))
                     .arg(output.name);
    }
    return names;
}

void SoundDevices::updateDsdOutputs()
{
    m_dsdOutputs = m_player.dsdOutputs();
    /* It stays chosen while it is unplugged or switched off */
    if (!m_dsdOutput.isNull() && !m_dsdOutputs.contains(m_dsdOutput))
        m_dsdOutputs << m_dsdOutput;
    emit dsdOutputsChanged();
}

void SoundDevices::setDsdOutput(int index)
{
    const DsdOutputInfo output = m_dsdOutputs.value(index);
    if (output == m_dsdOutput)
        return;
    m_dsdOutput = output;
    saveDsdOutput(m_settings, output);
    m_player.setDsdOutput(output);
    emit dsdOutputsChanged();
}

QString SoundDevices::formatText() const
{
    const StreamFormat &format = m_player.format();
    if (m_player.state() == Player::State::Stopped || !format.isValid())
        return QString();
    QString rate;
    if (!format.isDsd())
        rate = tr("%1 kHz").arg(QLocale().toString(format.sampleRate / 1000.0, 'g', 5));
    else if (m_dsdOutput.transport == DsdTransport::Dop)
        rate = tr("%1 (DoP)").arg(Formatting::dsdRate(format.sampleRate));
    else
        rate = tr("%1 (native)").arg(Formatting::dsdRate(format.sampleRate));
    if (m_player.isMixedDown())
        return tr("%1, mixed down to stereo").arg(rate);
    if (format.channels == 2)
        return tr("%1, stereo").arg(rate);
    return tr("%1, %2 channels").arg(rate).arg(format.channels);
}
