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

#include "trackmodel.h"

#include <algorithm>

void TrackModel::setRows(const QList<Row> &rows)
{
    beginResetModel();
    m_rows = rows;
    m_currentRow = -1;
    endResetModel();
}

void TrackModel::setCurrent(int row, State state)
{
    if (row == m_currentRow && state == m_state)
        return;
    const int oldRow = m_currentRow;
    m_currentRow = row;
    m_state = state;
    for (const int changed : {oldRow, row}) {
        if (changed >= 0 && changed < m_rows.size())
            emit dataChanged(index(changed), index(changed));
    }
}

int TrackModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : static_cast<int>(m_rows.size());
}

QVariant TrackModel::data(const QModelIndex &index, int role) const
{
    if (!checkIndex(index, CheckIndexOption::IndexIsValid))
        return QVariant();
    const Row &row = m_rows.at(index.row());
    switch (role) {
    case Qt::DisplayRole: return row.title;
    case NumberRole:      return row.number;
    case PerformerRole:   return row.performer;
    case DurationRole:    return row.duration;
    case HeadingRole:     return headingOf(index.row());
    case StateRole:       return index.row() == m_currentRow ? m_state : NotCurrent;
    default:              return QVariant();
    }
}

QString TrackModel::headingOf(int row) const
{
    const QString &album = m_rows.at(row).album;
    if (row > 0)
        return album == m_rows.at(row - 1).album ? QString() : album;
    const bool hasOthers = std::any_of(m_rows.begin(), m_rows.end(),
                                       [&album](const Row &other) { return other.album != album; });
    return hasOthers ? album : QString();
}
