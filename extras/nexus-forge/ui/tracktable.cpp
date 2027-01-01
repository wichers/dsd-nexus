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

#include "tracktable.h"
#include "icons.h"
#include "services/formatting.h"
#include "tableparts.h"
#include "tones.h"

#include <QHeaderView>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>

#include <algorithm>

namespace {

constexpr int TICK_WIDTH = 50;
constexpr int NUMBER_WIDTH = 44;
constexpr int SIGN_SIZE = 14;
constexpr int ROW_PADDING = 6;

/** The box for a track, or for all of them in the header */
void paintTick(QPainter *painter, const QRect &area, Qt::CheckState state, bool isItem, const QWidget *widget)
{
    const QStyle *style = widget->style();
    QStyleOptionViewItem box;
    box.initFrom(widget);
    box.state &= ~(QStyle::State_HasFocus | QStyle::State_MouseOver);
    box.state |= state == Qt::Checked ? QStyle::State_On
               : state == Qt::Unchecked ? QStyle::State_Off : QStyle::State_NoChange;
    box.rect = QRect(0, 0, style->pixelMetric(QStyle::PM_IndicatorWidth, &box, widget),
                     style->pixelMetric(QStyle::PM_IndicatorHeight, &box, widget));
    box.rect.moveCenter(area.center());
    box.rect.moveLeft(area.left());
    style->drawPrimitive(isItem ? QStyle::PE_IndicatorItemViewItemCheck : QStyle::PE_IndicatorCheckBox, &box,
                         painter, widget);
}

/** Colours of the rows, and the sign that plays a track in place of its number */
class TrackDelegate : public TableDelegate
{
public:
    TrackDelegate(const TrackModel *model, QObject *parent)
        : TableDelegate(ROW_PADDING, parent), m_model(model) {}

    /** The whole cell ticks a track */
    bool editorEvent(QEvent *event, QAbstractItemModel *model, const QStyleOptionViewItem &option,
                     const QModelIndex &index) override
    {
        if (index.column() != TrackModel::TickColumn)
            return TableDelegate::editorEvent(event, model, option, index);
        if (event->type() != QEvent::MouseButtonRelease
            || static_cast<QMouseEvent *>(event)->button() != Qt::LeftButton)
            return false;
        return model->setData(index, m_model->isChosen(index.row()) ? Qt::Unchecked : Qt::Checked,
                              Qt::CheckStateRole);
    }

protected:
    void initStyleOption(QStyleOptionViewItem *option, const QModelIndex &index) const override
    {
        TableDelegate::initStyleOption(option, index);
        const bool isCurrent = m_model->isCurrent(index.row());
        if (isCurrent)
            option->palette.setColor(QPalette::Text, toneColor(Tone::Accent, option->palette));
        else if (!m_model->isChosen(index.row()))
            option->palette.setColor(QPalette::Text, option->palette.color(QPalette::PlaceholderText));
        option->font.setBold(isCurrent);
        option->fontMetrics = QFontMetrics(option->font);
    }

    void paintContent(QPainter *painter, const QStyleOptionViewItem &cell, const QModelIndex &index,
                      const QRect &area) const override
    {
        const int row = index.row();
        if (index.column() == TrackModel::TickColumn) {
            paintTick(painter, area, m_model->isChosen(row) ? Qt::Checked : Qt::Unchecked, true, cell.widget);
        } else if (index.column() == TrackModel::NumberColumn
                   && (m_model->isCurrent(row) || (cell.state & QStyle::State_MouseOver))) {
            QRect sign(0, 0, SIGN_SIZE, SIGN_SIZE);
            sign.moveCenter(area.center());
            Icons::paint(painter, sign, m_model->isPlaying(row) ? QStringLiteral("pause") : QStringLiteral("play"),
                         textColor(cell));
        } else {
            TableDelegate::paintContent(painter, cell, index, area);
        }
    }

private:
    const TrackModel *m_model;
};

/** Has a box for all tracks over the ticks */
class TickHeader : public TableHeader
{
public:
    TickHeader(const TrackModel *model, TrackTable *table)
        : TableHeader(table), m_model(model), m_table(table)
    {
        setSectionsClickable(true);
    }

protected:
    void paintSection(QPainter *painter, const QRect &rect, int section) const override
    {
        TableHeader::paintSection(painter, rect, section);
        if (section == TrackModel::TickColumn && m_model->rowCount() > 0)
            paintTick(painter, contentOf(rect, section), m_model->chosenState(), false, this);
    }

    void mouseReleaseEvent(QMouseEvent *event) override
    {
        TableHeader::mouseReleaseEvent(event);
        if (event->button() == Qt::LeftButton
            && logicalIndexAt(event->position().toPoint()) == TrackModel::TickColumn) {
            emit m_table->allTicked(m_model->chosenState() != Qt::Checked);
        }
    }

private:
    const TrackModel *m_model;
    TrackTable *m_table;
};

} // namespace

/* === TrackModel === */

void TrackModel::setAlbum(const Album &album)
{
    const QList<Album::Track> tracks = album.shownTracks();
    const bool hasSameRows = album.id == m_album.id && album.channelTypes == m_album.channelTypes
        && tracks.size() == m_tracks.size();
    if (!hasSameRows)
        beginResetModel();
    m_album = album;
    m_tracks = tracks;
    /* A loose file does not know which track of the album it is */
    m_numbers.clear();
    for (qsizetype i = 0; i < tracks.size(); ++i) {
        const bool isFirst = i == 0 || tracks.at(i).channelType != tracks.at(i - 1).channelType;
        m_numbers << (isFirst ? 1 : m_numbers.last() + 1);
    }
    if (!hasSameRows) {
        endResetModel();
    } else if (!tracks.isEmpty()) {
        emit dataChanged(index(0, 0), index(rowCount() - 1, ColumnCount - 1));
        emit headerDataChanged(Qt::Horizontal, 0, ColumnCount - 1);
    }
}

void TrackModel::setPlaying(int row, bool isPaused)
{
    if (row == m_playing && isPaused == m_isPaused)
        return;
    const int before = m_playing;
    m_playing = row;
    m_isPaused = isPaused;
    for (const int changed : {before, row}) {
        if (changed >= 0 && changed < rowCount())
            emit dataChanged(index(changed, 0), index(changed, ColumnCount - 1));
    }
}

int TrackModel::chosenCount() const
{
    return static_cast<int>(std::count_if(m_tracks.begin(), m_tracks.end(),
                                          [](const Album::Track &track) { return track.isChosen; }));
}

Qt::CheckState TrackModel::chosenState() const
{
    const int count = chosenCount();
    return count == 0 ? Qt::Unchecked : count == rowCount() ? Qt::Checked : Qt::PartiallyChecked;
}

int TrackModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : static_cast<int>(m_tracks.size());
}

int TrackModel::columnCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : ColumnCount;
}

QVariant TrackModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid())
        return QVariant();
    const Album::Track &track = m_tracks.at(index.row());
    const int column = index.column();
    switch (role) {
    case Qt::CheckStateRole:
        return column == TickColumn ? QVariant(track.isChosen ? Qt::Checked : Qt::Unchecked) : QVariant();
    case Qt::TextAlignmentRole:
        if (column == NumberColumn)
            return int(Qt::AlignCenter);
        return int((column == LengthColumn ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignVCenter);
    case Qt::ToolTipRole:
        if (column == TitleColumn) {
            QStringList lines{m_album.titleOf(track)};
            if (!track.info.composer.isEmpty())
                lines << tr("Composer: %1").arg(track.info.composer);
            if (!track.info.isrc.isEmpty())
                lines << tr("ISRC: %1").arg(track.info.isrc);
            return lines.join(QLatin1Char('\n')).toHtmlEscaped().replace(QLatin1Char('\n'),
                                                                         QLatin1String("<br>"));
        }
        return column == NumberColumn ? (isPlaying(index.row()) ? tr("Pause") : tr("Play")) : QVariant();
    case Qt::AccessibleTextRole:
        return column == TickColumn ? tr("Convert %1").arg(m_album.titleOf(track))
                                    : data(index, Qt::DisplayRole);
    case Qt::DisplayRole:
        break;
    default:
        return QVariant();
    }

    switch (column) {
    case NumberColumn:    return m_numbers.at(index.row());
    case AreaColumn:      return AreaInfo::nameOf(track.channelType);
    case TitleColumn:     return m_album.titleOf(track);
    case PerformerColumn: return track.info.performer;
    case LengthColumn:    return Formatting::duration(track.info.seconds);
    default:              return QVariant();
    }
}

bool TrackModel::setData(const QModelIndex &index, const QVariant &value, int role)
{
    if (role != Qt::CheckStateRole || index.column() != TickColumn)
        return false;
    emit ticked(index.row(), value.toInt() == Qt::Checked);
    return true;
}

QVariant TrackModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (orientation != Qt::Horizontal)
        return QVariant();
    if (role == Qt::TextAlignmentRole)
        return int((section == LengthColumn ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignVCenter);
    if (role == Qt::ToolTipRole && section == TickColumn)
        return tr("Convert all tracks, or none");
    if (role != Qt::DisplayRole)
        return QVariant();
    switch (section) {
    case AreaColumn:      return tr("Area");
    case TitleColumn:     return tr("%1 of %2 tracks to convert").arg(chosenCount()).arg(rowCount());
    case PerformerColumn: return tr("Performer");
    case LengthColumn:    return tr("Length");
    default:              return QString();
    }
}

Qt::ItemFlags TrackModel::flags(const QModelIndex &index) const
{
    Qt::ItemFlags flags = QAbstractTableModel::flags(index) | Qt::ItemNeverHasChildren;
    if (index.column() == TickColumn)
        flags |= Qt::ItemIsUserCheckable;
    return flags;
}

/* === TrackTable === */

TrackTable::TrackTable(QWidget *parent)
    : QTreeView(parent)
    , m_model(new TrackModel(this))
{
    setObjectName(QStringLiteral("tracks"));
    setAccessibleName(tr("Tracks"));
    setModel(m_model);
    setHeader(new TickHeader(m_model, this));
    setItemDelegate(new TrackDelegate(m_model, this));
    setRootIsDecorated(false);
    setUniformRowHeights(true);
    setAllColumnsShowFocus(true);
    setFrameShape(QFrame::NoFrame);
    setMouseTracking(true);
    setEditTriggers(QAbstractItemView::NoEditTriggers);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    header()->setMinimumSectionSize(TICK_WIDTH);
    header()->setSectionResizeMode(QHeaderView::Fixed);
    header()->setSectionResizeMode(TrackModel::AreaColumn, QHeaderView::ResizeToContents);
    header()->setSectionResizeMode(TrackModel::TitleColumn, QHeaderView::Stretch);
    header()->setSectionResizeMode(TrackModel::PerformerColumn, QHeaderView::Stretch);
    header()->setSectionResizeMode(TrackModel::LengthColumn, QHeaderView::ResizeToContents);
    header()->resizeSection(TrackModel::TickColumn, TICK_WIDTH);
    header()->resizeSection(TrackModel::NumberColumn, NUMBER_WIDTH);

    connect(m_model, &TrackModel::ticked, this, &TrackTable::ticked);
    connect(this, &QTreeView::clicked, this, [this](const QModelIndex &index) {
        if (index.column() != TrackModel::NumberColumn)
            return;
        if (m_model->isCurrent(index.row()))
            emit toggleRequested();
        else
            emit playRequested(index.row());
    });
    connect(this, &QTreeView::doubleClicked, this, [this](const QModelIndex &index) {
        if (index.column() != TrackModel::NumberColumn && index.column() != TrackModel::TickColumn)
            emit playRequested(index.row());
    });
}

void TrackTable::setAlbum(const Album &album)
{
    m_model->setAlbum(album);
    setColumnHidden(TrackModel::AreaColumn, album.channelTypes.size() < 2);
}

void TrackTable::setPlaying(int row, bool isPaused)
{
    m_model->setPlaying(row, isPaused);
}

void TrackTable::keyPressEvent(QKeyEvent *event)
{
    const QModelIndex current = currentIndex();
    if (current.isValid() && (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)) {
        emit playRequested(current.row());
        return;
    }
    if (current.isValid() && event->key() == Qt::Key_Space) {
        emit ticked(current.row(), !m_model->isChosen(current.row()));
        return;
    }
    QTreeView::keyPressEvent(event);
}
