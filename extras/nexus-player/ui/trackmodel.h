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

#ifndef UI_TRACKMODEL_H
#define UI_TRACKMODEL_H

#include <QAbstractTableModel>
#include <QList>
#include <QString>

/** @brief The tracks in the list of the window */
class TrackModel : public QAbstractTableModel
{
    Q_OBJECT

public:
    enum Column { NumberColumn, TitleColumn, PerformerColumn, AlbumColumn, DurationColumn, ColumnCount };

    struct Row {
        QString album;
        int number = 0;
        QString title;
        QString performer;
        qint64 duration = 0;        ///< In milliseconds
    };

    using QAbstractTableModel::QAbstractTableModel;

    void setRows(const QList<Row> &rows);

    /** @param row The one that plays or is paused, or -1 */
    void setActive(int row, bool isPlaying);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    int columnCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override;

private:
    QList<Row> m_rows;
    int m_activeRow = -1;
    bool m_isPlaying = false;
};

#endif // UI_TRACKMODEL_H
