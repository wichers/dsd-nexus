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

#include <QDir>
#include <QGuiApplication>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QSettings>
#include <QUrl>

#include <clocale>

#include "nexus-player/version.h"
#include "player/audiooutput.h"
#include "player/player.h"
#include "ui/coverprovider.h"
#include "ui/playercontroller.h"

int main(int argc, char *argv[])
{
    /* Qt Multimedia only passes samples to the sound device here. Without this it also loads its
       plugin for media files, and with that FFmpeg. */
    qputenv("QT_MEDIA_BACKEND", "none");

    QGuiApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("nexus-player"));
    app.setApplicationDisplayName(QStringLiteral("Nexus Player"));
    app.setApplicationVersion(QStringLiteral(NEXUS_PLAYER_VERSION_STRING));
    app.setDesktopFileName(QStringLiteral("nexus-player"));
    app.setWindowIcon(QIcon(QStringLiteral(":/icons/nexus-player_128x128.png")));

    /* Qt takes over the number format of the system, but the libraries read numbers with a
       decimal point */
    std::setlocale(LC_NUMERIC, "C");

    DeviceOutput output;
    Player player(output);
    auto *covers = new CoverProvider;
    QSettings settings(QSettings::IniFormat, QSettings::UserScope, app.applicationName(), app.applicationName());
    PlayerController controller(player, *covers, settings);

    QQmlApplicationEngine engine;
    engine.addImageProvider(QStringLiteral("cover"), covers);   /* takes ownership */
    engine.rootContext()->setContextProperty(QStringLiteral("playerController"), &controller);
    engine.load(QUrl(QStringLiteral("qrc:/main.qml")));
    if (engine.rootObjects().isEmpty())
        return EXIT_FAILURE;

    QList<QUrl> files;
    const QStringList arguments = app.arguments().mid(1);
    for (const QString &argument : arguments)
        files << QUrl::fromUserInput(argument, QDir::currentPath(), QUrl::AssumeLocalFile);
    controller.openFiles(files);

    return app.exec();
}
