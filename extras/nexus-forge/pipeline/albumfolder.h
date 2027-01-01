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

#ifndef PIPELINE_ALBUMFOLDER_H
#define PIPELINE_ALBUMFOLDER_H

#include <QSet>
#include <QString>
#include <QStringList>

#include <map>
#include <tuple>

/**
 * @brief The folder that the tasks of an album put their files in
 *
 * The first task that runs makes a new folder, and the others use it too. A task that would
 * replace files of a completed one starts another new folder. Only the conversion thread uses it.
 */
class AlbumFolder
{
public:
    AlbumFolder() = default;
    /**
     * @param hasAreas Both areas are converted, so each gets a folder in that of the album
     * @param hasTrackFiles Each task converts the file of one track or a few
     */
    AlbumFolder(bool hasAreas, bool hasTrackFiles)
        : m_hasAreas(hasAreas), m_hasTrackFiles(hasTrackFiles) {}

    bool hasAreas() const { return m_hasAreas; }
    bool hasTrackFiles() const { return m_hasTrackFiles; }

    /** @brief What a task is going to write */
    struct Request {
        QString outputDir;
        int albumFormat = 0;
        int disc = 0;
        QString albumName;
        QString subfolder;      ///< In the folder of the album, or empty
        QStringList names;      ///< Of the files, without extension
    };
    /** @return The folder for these files, or an empty string if all numbered names are taken */
    QString choose(const Request &request);

    /** @brief The task that chose last has written its files */
    void setComplete();

private:
    bool m_hasAreas = false;
    bool m_hasTrackFiles = false;
    std::map<std::tuple<QString, int, int>, QString> m_paths;   /* By output folder, name format, disc */
    QStringList m_files;        /* Of the last task */
    QSet<QString> m_complete;
};

#endif // PIPELINE_ALBUMFOLDER_H
