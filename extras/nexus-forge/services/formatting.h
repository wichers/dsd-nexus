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
