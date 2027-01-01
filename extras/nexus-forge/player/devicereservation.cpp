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

#include "devicereservation.h"

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDBusReply>
#include <QElapsedTimer>
#include <QThread>

namespace {

constexpr int TIMEOUT_MS = 2000;
constexpr int RETRY_MS = 20;

const QString INTERFACE = QStringLiteral("org.freedesktop.ReserveDevice1");

QString serviceOf(const QString &device)
{
    return INTERFACE + QLatin1Char('.') + device;
}

QString pathOf(const QString &device)
{
    return QStringLiteral("/org/freedesktop/ReserveDevice1/") + device;
}

bool isOurs(const QDBusReply<QDBusConnectionInterface::RegisterServiceReply> &reply)
{
    return reply.isValid() && reply.value() == QDBusConnectionInterface::ServiceRegistered;
}

} // namespace

DeviceReservation::DeviceReservation(int card)
    : m_device(QStringLiteral("Audio%1").arg(card))
{
}

DeviceReservation::~DeviceReservation()
{
    if (!m_isAcquired)
        return;
    QDBusConnection bus = QDBusConnection::sessionBus();
    bus.interface()->unregisterService(serviceOf(m_device));
    bus.unregisterObject(pathOf(m_device));
}

bool DeviceReservation::acquire()
{
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected())
        return true;

    const QString service = serviceOf(m_device);
    m_isAcquired = isOurs(bus.interface()->registerService(
        service, QDBusConnectionInterface::DontQueueService));
    if (!m_isAcquired) {
        QDBusMessage request = QDBusMessage::createMethodCall(service, pathOf(m_device), INTERFACE,
                                                              QStringLiteral("RequestRelease"));
        request << priority();
        const QDBusReply<bool> reply = bus.call(request, QDBus::Block, TIMEOUT_MS);
        /* It can answer first and close the card afterwards */
        QElapsedTimer timer;
        timer.start();
        while (reply.isValid() && reply.value() && !m_isAcquired && timer.elapsed() < TIMEOUT_MS) {
            m_isAcquired = isOurs(bus.interface()->registerService(
                service, QDBusConnectionInterface::ReplaceExistingService));
            if (!m_isAcquired)
                QThread::msleep(RETRY_MS);
        }
    }
    if (m_isAcquired) {
        bus.registerObject(pathOf(m_device), this,
                           QDBusConnection::ExportScriptableSlots | QDBusConnection::ExportAllProperties);
    }
    return m_isAcquired;
}

/** Sound servers have a negative one */
int DeviceReservation::priority()
{
    return 10;
}

QString DeviceReservation::applicationName()
{
    return QCoreApplication::applicationName();
}

bool DeviceReservation::RequestRelease(int /*priority*/)
{
    return false;
}
