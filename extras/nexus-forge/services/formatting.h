/*
 * DSD Nexus - Qt6 frontend for DSD audio conversion
 * Copyright (c) 2026 Alexander Wichers
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef FORMATTING_H
#define FORMATTING_H

#include <QString>
#include <QtGlobal>

/** @brief Turns numbers into text for the user */
namespace Formatting {

QString duration(double seconds);           ///< "9:22" or "1:15:12"
QString size(quint64 bytes);                ///< "2.9 GB"
QString transferRate(double bytesPerSecond); ///< "212.4 MB/s"
QString timesRealTime(double speed);        ///< "38x"
QString dsdRate(quint32 sampleRate);        ///< "DSD64"

} // namespace Formatting

#endif // FORMATTING_H
