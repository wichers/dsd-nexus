/*
 * DSD Nexus - Qt6 frontend for DSD audio conversion
 * Copyright (c) 2026 Alexander Wichers
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "applog.h"

extern "C" {
#include <dsd-nexus/version.h>
#include <libsautil/log.h>
#include <libsautil/log_file.h>
}

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSettings>
#include <QSysInfo>

namespace {

constexpr qint64 MAX_FILE_SIZE = 1024 * 1024;

QtMessageHandler previousHandler = nullptr;

int levelOf(QtMsgType type)
{
    switch (type) {
    case QtDebugMsg:    return SA_LOG_DEBUG;
    case QtInfoMsg:     return SA_LOG_INFO;
    case QtWarningMsg:  return SA_LOG_WARNING;
    default:            return SA_LOG_ERROR;
    }
}

void handleMessage(QtMsgType type, const QMessageLogContext &context, const QString &message)
{
    sa_log_file_only(levelOf(type), "%s", message.toUtf8().constData());
    if (previousHandler)
        previousHandler(type, context, message);
}

QString inSettingsFolder(const QString &name)
{
    return QFileInfo(QSettings().fileName()).absoluteDir().filePath(name);
}

} // namespace

QString AppLog::path()
{
    return inSettingsFolder(QStringLiteral("nexus-forge.log"));
}

void AppLog::open()
{
    const QString file = path();
    QDir().mkpath(QFileInfo(file).absolutePath());
    if (QFileInfo(file).size() > MAX_FILE_SIZE) {
        const QString old = inSettingsFolder(QStringLiteral("nexus-forge.old.log"));
        QFile::remove(old);
        QFile::rename(file, old);
    }

    if (sa_log_open_file(file.toUtf8().constData()) != 0) {
        qWarning("The log file cannot be opened: %s", qUtf8Printable(file));
        return;
    }
    previousHandler = qInstallMessageHandler(handleMessage);
    sa_log_file_only(SA_LOG_INFO, "Nexus Forge " DSD_NEXUS_VERSION_STRING ", Qt %s, %s, %s",
                     qVersion(), qUtf8Printable(QSysInfo::prettyProductName()),
                     qUtf8Printable(QSysInfo::currentCpuArchitecture()));
}

void AppLog::close()
{
    if (previousHandler) {
        qInstallMessageHandler(previousHandler);
        previousHandler = nullptr;
    }
    sa_log_close_file();
}

void AppLog::error(const QString &message)
{
    sa_log_file_only(SA_LOG_ERROR, "%s", message.toUtf8().constData());
}
