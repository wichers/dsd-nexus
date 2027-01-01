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

#ifndef PLAYER_SOUNDDEVICES_H
#define PLAYER_SOUNDDEVICES_H

#include <QMediaDevices>
#include <QObject>
#include <QStringList>

#include "player.h"

class QSettings;

/** @brief The sound device and the output for DSD that the user chose for a player */
class SoundDevices : public QObject
{
    Q_OBJECT

public:
    /** @param settings Keeps the output for DSD for the next start of the program */
    SoundDevices(Player &player, QSettings &settings, QObject *parent = nullptr);

    QStringList audioDevices() const;
    /** @brief -1 for the default device */
    int audioDeviceIndex() const;
    /** @param index In audioDevices, or -1 for the default device */
    void setAudioDevice(int index);

    QStringList dsdOutputs() const;
    /** @brief -1 if DSD is converted to PCM */
    int dsdOutputIndex() const { return static_cast<int>(m_dsdOutputs.indexOf(m_dsdOutput)); }
    /** @brief Look which outputs are there. The system does not tell when they change. */
    void updateDsdOutputs();
    /** @param index In dsdOutputs, or -1 to convert DSD to PCM */
    void setDsdOutput(int index);

    /** @brief What the device gets now, such as "96 kHz, stereo"; empty if the player is stopped */
    QString formatText() const;

signals:
    void audioDevicesChanged();
    void dsdOutputsChanged();

private:
    void updateDevices();

    Player &m_player;
    QSettings &m_settings;
    QMediaDevices m_devices;
    QByteArray m_device;            ///< ID of the chosen one; empty for the default device
    QAudioDevice m_usedDevice;
    QList<DsdOutputInfo> m_dsdOutputs;
    DsdOutputInfo m_dsdOutput;      ///< Chosen one, or null
};

#endif // PLAYER_SOUNDDEVICES_H
