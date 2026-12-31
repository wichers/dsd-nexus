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

#include <QAbstractListModel>
#include <QList>
#include <QString>

/** @brief The tracks in the list of the window */
class TrackModel : public QAbstractListModel
{
    Q_OBJECT

public:
    struct Row {
        QString album;              ///< Heading above the tracks of an album
        int number = 0;
        QString title;
        QString performer;
        qint64 duration = 0;        ///< In milliseconds
    };

    using QAbstractListModel::QAbstractListModel;

    void setRows(const QList<Row> &rows);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

private:
    enum Role { AlbumRole = Qt::UserRole, NumberRole, TitleRole, PerformerRole, DurationRole };

    QList<Row> m_rows;
};

#endif // UI_TRACKMODEL_H
