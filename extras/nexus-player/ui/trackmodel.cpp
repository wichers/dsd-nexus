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
#include "formatting.h"
#include "icons.h"

#include <QFont>

void TrackModel::setRows(const QList<Row> &rows)
{
    beginResetModel();
    m_rows = rows;
    m_activeRow = -1;
    endResetModel();
}

void TrackModel::setActive(int row, bool isPlaying)
{
    if (row == m_activeRow && isPlaying == m_isPlaying)
        return;
    const int oldRow = m_activeRow;
    m_activeRow = row;
    m_isPlaying = isPlaying;
    for (const int changed : {oldRow, row}) {
        if (changed >= 0 && changed < m_rows.size())
            emit dataChanged(index(changed, 0), index(changed, ColumnCount - 1));
    }
}

int TrackModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : static_cast<int>(m_rows.size());
}

int TrackModel::columnCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : ColumnCount;
}

QVariant TrackModel::data(const QModelIndex &index, int role) const
{
    if (!checkIndex(index, CheckIndexOption::IndexIsValid))
        return QVariant();
    const Row &row = m_rows.at(index.row());
    const bool isActive = index.row() == m_activeRow;
    if (role == Qt::FontRole && isActive) {
        QFont font;
        font.setBold(true);
        return font;
    }
    if (role == Qt::DecorationRole && isActive && index.column() == NumberColumn)
        return Icons::text(m_isPlaying ? Icons::Shape::Play : Icons::Shape::Pause);
    if (role != Qt::DisplayRole)
        return QVariant();
    switch (index.column()) {
    case NumberColumn:    return isActive ? QVariant() : row.number;
    case TitleColumn:     return row.title;
    case PerformerColumn: return row.performer;
    case AlbumColumn:     return row.album;
    case DurationColumn:  return formatTime(row.duration);
    default:              return QVariant();
    }
}

QVariant TrackModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole)
        return QVariant();
    switch (section) {
    case NumberColumn:    return tr("Track");
    case TitleColumn:     return tr("Title");
    case PerformerColumn: return tr("Artist");
    case AlbumColumn:     return tr("Album");
    case DurationColumn:  return tr("Length");
    default:              return QVariant();
    }
}
