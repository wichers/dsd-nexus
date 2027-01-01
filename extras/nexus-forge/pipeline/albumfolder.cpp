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

#include "albumfolder.h"

#include <QDir>

extern "C" {
#include <libsautil/mem.h>
#include <libsautil/sa_path.h>
}

#include <algorithm>

namespace {

QString newFolder(const QString &parent, const QString &name)
{
    char *path = sa_unique_folder(parent.toUtf8().constData(), name.toUtf8().constData());
    const QString folder = QDir::fromNativeSeparators(QString::fromUtf8(path));
    sa_free(path);
    return folder;
}

/** Equal for names that are one file on Windows and macOS */
QStringList filesIn(const QString &folder, const QStringList &names)
{
    QStringList files;
    for (const QString &name : names)
        files << (folder + QLatin1Char('/') + name).toCaseFolded();
    return files;
}

} // namespace

QString AlbumFolder::choose(const Request &request)
{
    const QString subfolder = request.subfolder.isEmpty() ? QString()
                                                          : QLatin1Char('/') + request.subfolder;
    QString &path = m_paths[{request.outputDir, request.mask, request.disc, request.area}];

    m_files = filesIn(path + subfolder, request.names);
    const bool replacesFiles = std::any_of(m_files.cbegin(), m_files.cend(), [&](const QString &file) {
        return m_complete.contains(file);
    });
    if (path.isEmpty() || replacesFiles) {
        path = newFolder(request.outputDir, request.albumFolder);
        m_files = filesIn(path + subfolder, request.names);
    }
    return path.isEmpty() ? QString() : path + subfolder;
}

void AlbumFolder::setComplete()
{
    for (const QString &file : std::as_const(m_files))
        m_complete.insert(file);
}
