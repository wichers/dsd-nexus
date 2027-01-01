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

#include "notifier.h"

#include <QGuiApplication>

#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)

#include <QSystemTrayIcon>
#include <QTimer>

void Notifier::show(const QString &message, bool isWarning)
{
    constexpr int SHOWN_MS = 10000;

    /* These systems only show messages of an icon in the tray, which goes away with the message */
    auto *icon = new QSystemTrayIcon(QGuiApplication::windowIcon(), this);
    icon->show();
    icon->showMessage(QGuiApplication::applicationDisplayName(), message,
                      isWarning ? QSystemTrayIcon::Warning : QSystemTrayIcon::Information, SHOWN_MS);
    QTimer::singleShot(SHOWN_MS, icon, &QObject::deleteLater);
}

#else

#include <QDBusConnection>
#include <QDBusMessage>
#include <QVariantMap>

void Notifier::show(const QString &message, bool isWarning)
{
    constexpr int DEFAULT_TIME = -1;
    constexpr uint NEW_MESSAGE = 0;

    /* https://specifications.freedesktop.org/notification-spec/latest/protocol.html */
    QDBusMessage call = QDBusMessage::createMethodCall(QStringLiteral("org.freedesktop.Notifications"),
                                                       QStringLiteral("/org/freedesktop/Notifications"),
                                                       QStringLiteral("org.freedesktop.Notifications"),
                                                       QStringLiteral("Notify"));
    call << QGuiApplication::applicationDisplayName() << NEW_MESSAGE
         << (isWarning ? QStringLiteral("dialog-warning") : QGuiApplication::desktopFileName())
         << QGuiApplication::applicationDisplayName() << message.toHtmlEscaped() << QStringList()
         << QVariantMap{{QStringLiteral("desktop-entry"), QGuiApplication::desktopFileName()}} << DEFAULT_TIME;
    QDBusConnection::sessionBus().send(call);
}

#endif
