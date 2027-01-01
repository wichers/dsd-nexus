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

QString Formatting::dsdRate(quint32 sampleRate)
{
    /* DSD64 is 64 times the rate of a CD; the 48 kHz family has the same names */
    for (const quint32 base : {44100u, 48000u}) {
        if (sampleRate > 0 && sampleRate % (64 * base) == 0)
            return QStringLiteral("DSD%1").arg(sampleRate / base);
    }
    return QStringLiteral("%1 Hz").arg(sampleRate);
}
