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

#ifndef APPLOG_H
#define APPLOG_H

#include <QString>

/** @brief The log file of the program, for bug reports */
namespace AppLog {

/**
 * @brief Write all messages of the libraries and of Qt to path() from here on
 *
 * Needs the location of the settings. A large file of earlier runs is kept
 * under another name. The program works without a log if there cannot be one.
 */
void open();
void close();

/** @brief nexus-forge.log in the folder of the settings */
QString path();

/** @brief Write what a window shows, such as why a conversion failed */
void error(const QString &message);

} // namespace AppLog

#endif // APPLOG_H
