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

#include "trackdelegate.h"
#include "formatting.h"
#include "icons.h"
#include "theme.h"
#include "trackmodel.h"

#include <QFontDatabase>
#include <QPainter>

namespace {

constexpr int ROW_HEIGHT = 44;
constexpr int MARGIN = 10;
constexpr int SPACING = 12;
constexpr int NUMBER_WIDTH = 28;
constexpr int ICON_SIZE = 14;
constexpr int HEADING_TOP = 12;
constexpr int HEADING_BOTTOM = 6;

QFont headingFont(const QFont &font) { return Theme::sized(font, 13, true); }

int headingHeight(const QFont &font, const QString &heading)
{
    return heading.isEmpty() ? 0 : HEADING_TOP + QFontMetrics(headingFont(font)).height() + HEADING_BOTTOM;
}

/** One line, which ends in "..." if it does not fit */
void drawLine(QPainter *painter, const QRect &rect, const QFont &font, const QColor &color, const QString &text,
              Qt::Alignment alignment = Qt::AlignLeft)
{
    painter->setFont(font);
    painter->setPen(color);
    painter->drawText(rect, static_cast<int>(alignment | Qt::AlignVCenter) | Qt::TextSingleLine,
                      QFontMetrics(font).elidedText(text, Qt::ElideRight, rect.width()));
}

} // namespace

QSize TrackDelegate::sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    return QSize(200, headingHeight(option.font, index.data(TrackModel::HeadingRole).toString()) + ROW_HEIGHT);
}

void TrackDelegate::paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    const int state = index.data(TrackModel::StateRole).toInt();
    const bool isCurrent = state != TrackModel::NotCurrent;
    QRect row = option.rect;

    painter->save();
    const QString heading = index.data(TrackModel::HeadingRole).toString();
    if (!heading.isEmpty()) {
        row.setTop(row.top() + headingHeight(option.font, heading));
        const QRect top(option.rect.topLeft(), QPoint(row.right(), row.top() - 1));
        drawLine(painter, top.adjusted(MARGIN, HEADING_TOP, -MARGIN, -HEADING_BOTTOM), headingFont(option.font),
                 Theme::ACCENT, heading);
    }

    if (isCurrent || (option.state & QStyle::State_MouseOver)) {
        painter->setRenderHint(QPainter::Antialiasing);
        painter->setPen(Qt::NoPen);
        painter->setBrush(QColor(255, 255, 255, isCurrent ? 18 : 10));
        painter->drawRoundedRect(row, Theme::RADIUS, Theme::RADIUS);
    }
    row.adjust(MARGIN, 0, -MARGIN, 0);

    QRect number = row;
    number.setWidth(NUMBER_WIDTH);
    if (state == TrackModel::Playing || state == TrackModel::Paused) {
        QRect icon(0, 0, ICON_SIZE, ICON_SIZE);
        icon.moveCenter(number.center());
        Icons::draw(painter, icon, state == TrackModel::Playing ? Icons::Shape::Play : Icons::Shape::Pause,
                    Theme::ACCENT);
    } else {
        drawLine(painter, number, Theme::sized(option.font, 13), Theme::MUTED,
                 index.data(TrackModel::NumberRole).toString(), Qt::AlignHCenter);
    }

    const QString duration = formatTime(index.data(TrackModel::DurationRole).toLongLong());
    const QFont durationFont = Theme::sized(QFontDatabase::systemFont(QFontDatabase::FixedFont), 12);
    QRect length = row;
    length.setLeft(row.right() - QFontMetrics(durationFont).horizontalAdvance(duration));
    drawLine(painter, length, durationFont, Theme::MUTED, duration, Qt::AlignRight);

    const QFont titleFont = Theme::sized(option.font, 14);
    const QFont performerFont = Theme::sized(option.font, 11);
    const QString performer = index.data(TrackModel::PerformerRole).toString();
    const int titleHeight = QFontMetrics(titleFont).height();
    const int performerHeight = performer.isEmpty() ? 0 : QFontMetrics(performerFont).height();
    QRect title(number.right() + SPACING, row.top() + (ROW_HEIGHT - titleHeight - performerHeight) / 2, 0, titleHeight);
    title.setRight(length.left() - SPACING);
    drawLine(painter, title, titleFont, isCurrent ? Theme::ACCENT : Theme::TEXT, index.data().toString());
    drawLine(painter, QRect(title.left(), title.bottom() + 1, title.width(), performerHeight), performerFont,
             Theme::MUTED, performer);
    painter->restore();
}
