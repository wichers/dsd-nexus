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

#ifndef PIPELINE_DISCLIBRARY_H
#define PIPELINE_DISCLIBRARY_H

#include "album.h"

#include <QAbstractListModel>
#include <QThreadPool>

#include <atomic>

/**
 * @brief The albums that are open
 *
 * Folders are searched and files are read on other threads. The model has the name of each album;
 * a view gets the rest from album().
 */
class DiscLibrary : public QAbstractListModel
{
    Q_OBJECT

public:
    explicit DiscLibrary(QObject *parent = nullptr);
    /** @brief Waits for the file that is being read */
    ~DiscLibrary() override;

    /** @brief Open files, and those in folders. Files that could not be read are read again. */
    void openPaths(const QStringList &paths);
    /** @brief Open what is in a drive or on a server now */
    void openDisc(const QString &source);
    void readAgain(int id);
    /** @brief A file was written: read it again if it is open */
    void fileChanged(const QString &path);
    void close(const QList<int> &ids);

    int count() const { return static_cast<int>(m_albums.size()); }
    const Album &at(int row) const { return m_albums.at(row); }
    const Album *album(int id) const;       ///< nullptr if it is not open
    int rowOf(int id) const;                ///< -1 if it is not open
    bool isReading() const;                 ///< Whether any album is

    void chooseAreas(int id, const QList<int> &channelTypes);
    /** @param index In Album::shownTracks() */
    void chooseTrack(int id, int index, bool isChosen);
    void chooseAllTracks(int id, bool isChosen);

    /** @brief The disc is being copied: use the copy from now on */
    void useCopy(int id, const QString &isoPath, const std::shared_ptr<DiscCopy> &copy);
    /** @brief The copy has ended. Use the image, or the disc again if there is none. */
    void endCopy(int id, bool isComplete);

    /** @brief Names of the files that can be opened, for a file dialog */
    static QStringList namePatterns();

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role) const override;

signals:
    /** @brief The albums that belong to the paths or disc; empty if a folder has none */
    void opened(const QList<int> &ids);
    /** @brief A file turned out to be a track of an album that is open. Its own entry goes away next. */
    void merged(int id, int intoId);
    /** @brief A drive or server will be read, so nothing else may use it */
    void sourceNeeded(const QString &source);

private:
    struct Result {
        DiscInfo disc;
        QImage thumbnail;
        QString error;
    };

    int add(const QString &path);
    void read(int id);
    void setResult(int id, const Result &result);
    bool mergeIntoAlbum(int row);
    Album *find(int id);
    void notify(int id);

    std::atomic<bool> m_isClosing{false};
    QThreadPool m_reader;
    QThreadPool m_discReader;       ///< A server that does not answer does not hold up files
    QList<Album> m_albums;
    QHash<int, QString> m_copiedDiscs;  ///< Drive or server of an album that uses a copy
    int m_lastId = 0;
};

#endif // PIPELINE_DISCLIBRARY_H
