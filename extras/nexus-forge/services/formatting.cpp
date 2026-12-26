/*
 * DSD Nexus - Qt6 frontend for DSD audio conversion
 * Copyright (c) 2026 Alexander Wichers
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "formatting.h"

#include <QLocale>

QString Formatting::duration(double seconds)
{
    const qint64 total = seconds > 0.0 ? qRound64(seconds) : 0;
    const qint64 hours = total / 3600;
    const qint64 minutes = total / 60 % 60;
    const QString secs = QStringLiteral("%1").arg(total % 60, 2, 10, QLatin1Char('0'));

    if (hours > 0) {
        return QStringLiteral("%1:%2:%3")
            .arg(hours)
            .arg(minutes, 2, 10, QLatin1Char('0'))
            .arg(secs);
    }
    return QStringLiteral("%1:%2").arg(minutes).arg(secs);
}

QString Formatting::size(quint64 bytes)
{
    return QLocale().formattedDataSize(static_cast<qint64>(bytes), 1,
                                       QLocale::DataSizeSIFormat);
}

QString Formatting::transferRate(double bytesPerSecond)
{
    return QStringLiteral("%1/s").arg(size(static_cast<quint64>(qMax(0.0, bytesPerSecond))));
}

QString Formatting::timesRealTime(double speed)
{
    return QStringLiteral("%1\u00d7").arg(QLocale().toString(speed, 'f', speed < 10.0 ? 1 : 0));
}
