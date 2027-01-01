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

#include <QApplication>
#include <QDir>
#include <QIcon>
#include <QSettings>
#include <QStyle>

#include <clocale>

#include <nexus-forge/version.h>

#include "pipeline/outputsettings.h"
#include "pipeline/session.h"
#include "player/audiooutput.h"
#include "services/applog.h"
#include "services/notifier.h"
#include "ui/fusionstyle.h"
#include "ui/mainwindow.h"

int main(int argc, char *argv[])
{
    /* Qt Multimedia only passes samples to the sound device here. Without this it also loads its
       plugin for media files, and with that FFmpeg. */
    qputenv("QT_MEDIA_BACKEND", "none");

    QApplication app(argc, argv);
#ifdef Q_OS_WIN
    const bool isFusion = true;     /* The style of Windows 10 has no dark colours */
#else
    const bool isFusion = app.style()->name().compare(QLatin1String("fusion"), Qt::CaseInsensitive) == 0;
#endif
    if (isFusion)
        app.setStyle(new FusionStyle);
    app.setOrganizationName(QStringLiteral(APP_ORGANIZATION));
    app.setApplicationName(QStringLiteral(APP_NAME));
    app.setApplicationVersion(QStringLiteral(NEXUS_FORGE_VERSION_STRING));
    app.setDesktopFileName(QStringLiteral("nexus-forge"));
    QIcon icon;
    const QDir iconFiles(QStringLiteral(":/app/icons"));
    const QStringList iconNames = iconFiles.entryList();
    for (const QString &name : iconNames)
        icon.addFile(iconFiles.filePath(name));
    app.setWindowIcon(icon);

    /* Qt takes over the number format of the system, but the libraries read and write numbers
       with a decimal point */
    std::setlocale(LC_NUMERIC, "C");

    QSettings::setDefaultFormat(QSettings::IniFormat);
    AppLog::open();
    OutputSettings::migrate();
    int status = EXIT_SUCCESS;
    {
        QSettings settings;
        DeviceOutput output;
        Session session(output, settings);
        Notifier notifier;
        MainWindow window(session);
        QObject::connect(&window, &MainWindow::notified, &notifier, &Notifier::show);
        window.show();
        window.openPaths(app.arguments().mid(1));
        status = app.exec();
    }
    AppLog::close();
    return status;
}
