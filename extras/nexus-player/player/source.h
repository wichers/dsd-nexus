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

#ifndef PLAYER_SOURCE_H
#define PLAYER_SOURCE_H

#include <QString>
#include <QStringList>

#include <memory>

#include <libdsdpipe/dsdpipe.h>

/** @brief Files that can be played */
namespace Source {

using Pipe = std::unique_ptr<dsdpipe_t, decltype(&dsdpipe_destroy)>;

/** @brief Extensions of the files that open() accepts, without the dot */
QStringList extensions();

bool isSupported(const QString &path);

/**
 * @brief Open a file, with the pauses between its tracks
 * @param area Used for SACD images only
 * @param error Receives the reason of a failure
 * @return A pipe without outputs, or nothing on failure
 */
Pipe open(const QString &path, dsdpipe_channel_type_t area, QString *error);

/** @brief Description of a failed call */
QString errorText(dsdpipe_t *pipe, int result);

} // namespace Source

#endif // PLAYER_SOURCE_H
