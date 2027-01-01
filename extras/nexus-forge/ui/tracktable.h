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

#ifndef UI_TRACKTABLE_H
#define UI_TRACKTABLE_H

#include <QAbstractTableModel>
#include <QTreeView>

#include "pipeline/album.h"

/** @brief The tracks of an album, with what is converted and played */
class TrackModel : public QAbstractTableModel
{
    Q_OBJECT

public:
    enum Column { TickColumn, NumberColumn, AreaColumn, TitleColumn, PerformerColumn, LengthColumn,
                  ColumnCount };

    using QAbstractTableModel::QAbstractTableModel;

    void setAlbum(const Album &album);
    /** @param row Track that is played, or -1 */
    void setPlaying(int row, bool isPaused);

    bool isPlaying(int row) const { return row == m_playing && !m_isPaused; }
    bool isCurrent(int row) const { return row == m_playing; }
    bool isChosen(int row) const { return m_tracks.at(row).isChosen; }
    /** @brief All, none or some of the tracks */
    Qt::CheckState chosenState() const;

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    int columnCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    /** @brief Asks for a change with ticked() */
    bool setData(const QModelIndex &index, const QVariant &value, int role) override;
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override;
    Qt::ItemFlags flags(const QModelIndex &index) const override;

signals:
    void ticked(int row, bool isChosen);

private:
    int chosenCount() const;

    Album m_album;
    QList<Album::Track> m_tracks;
    QList<int> m_numbers;           ///< In the area, from 1
    int m_playing = -1;
    bool m_isPaused = false;
};

/** @brief Shows a TrackModel. Rows are indexes in Album::shownTracks(). */
class TrackTable : public QTreeView
{
    Q_OBJECT

public:
    explicit TrackTable(QWidget *parent = nullptr);

    void setAlbum(const Album &album);
    void setPlaying(int row, bool isPaused);

signals:
    void ticked(int row, bool isChosen);
    void allTicked(bool isChosen);
    /** @brief Play the track from its start */
    void playRequested(int row);
    /** @brief Play or pause the track, which is the current one */
    void toggleRequested();

protected:
    void keyPressEvent(QKeyEvent *event) override;

private:
    TrackModel *m_model;
};

#endif // UI_TRACKTABLE_H
