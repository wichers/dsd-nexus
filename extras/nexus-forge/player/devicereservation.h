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

#ifndef PLAYER_DEVICERESERVATION_H
#define PLAYER_DEVICERESERVATION_H

#include <QObject>
#include <QString>

/**
 * @brief Keeps a sound card for this program on Linux
 *
 * PipeWire, PulseAudio and JACK let go of a card when another program asks for its name on the
 * session bus. They take it back when this object is gone.
 */
class DeviceReservation : public QObject
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.ReserveDevice1")
    Q_PROPERTY(int Priority READ priority)
    Q_PROPERTY(QString ApplicationName READ applicationName)
    Q_PROPERTY(QString ApplicationDeviceName READ applicationDeviceName)

public:
    /** @param card Number of the card in ALSA */
    explicit DeviceReservation(int card);
    ~DeviceReservation() override;

    /** @return false if another program does not give up the card. Without a session bus there is nobody to ask. */
    bool acquire();

    static int priority();
    static QString applicationName();
    QString applicationDeviceName() const { return m_device; }

public slots:
    /** @brief Request of another program. Refused, because playing would stop. */
    Q_SCRIPTABLE bool RequestRelease(int priority);

private:
    const QString m_device;
    bool m_isAcquired = false;
};

#endif // PLAYER_DEVICERESERVATION_H
