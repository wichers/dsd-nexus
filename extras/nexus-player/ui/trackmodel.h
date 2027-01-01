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

/** @brief The tracks in the list of the window. The title is the text of an item. */
class TrackModel : public QAbstractListModel
{
    Q_OBJECT

public:
    enum Role {
        NumberRole = Qt::UserRole,
        PerformerRole,
        DurationRole,               ///< In milliseconds
        HeadingRole,                ///< Album that starts with this track, if the list has several
        StateRole
    };
    enum State { NotCurrent, Stopped, Paused, Playing };

    struct Row {
        QString album;
        int number = 0;
        QString title;
        QString performer;
        qint64 duration = 0;        ///< In milliseconds
    };

    using QAbstractListModel::QAbstractListModel;

    void setRows(const QList<Row> &rows);
    void setCurrent(int row, State state);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role) const override;

private:
    QString headingOf(int row) const;

    QList<Row> m_rows;
    int m_currentRow = -1;
    State m_state = Stopped;
};

#endif // UI_TRACKMODEL_H
