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

#include "tableparts.h"

#include <QPainter>

namespace {

constexpr int PAGE_MARGIN = 20;
constexpr int GAP = 8;              /* On both sides of a column */
constexpr int HEADER_PADDING = 7;
constexpr int ROUNDING = 2;         /* A text can need a little more than its measured width */

int leftOf(int column)
{
    return column == 0 ? PAGE_MARGIN : GAP;
}

QRect withoutGaps(const QRect &cell, int column)
{
    return cell.adjusted(leftOf(column), 0, -GAP, 0);
}

QFont headerFont(QFont font)
{
    font.setWeight(QFont::DemiBold);
    return font;
}

} // namespace

/* === TableHeader === */

TableHeader::TableHeader(QWidget *parent)
    : QHeaderView(Qt::Horizontal, parent)
{
    setSectionsMovable(false);
    setStretchLastSection(false);
    setHighlightSections(false);
}

QSize TableHeader::sizeHint() const
{
    return {QHeaderView::sizeHint().width(), QFontMetrics(headerFont(font())).height() + 2 * HEADER_PADDING};
}

QSize TableHeader::sectionSizeFromContents(int section) const
{
    const QString text = model()->headerData(section, orientation()).toString();
    return {leftOf(section) + QFontMetrics(headerFont(font())).horizontalAdvance(text) + ROUNDING + GAP,
            sizeHint().height()};
}

void TableHeader::paintEvent(QPaintEvent *event)
{
    {
        QPainter painter(viewport());
        painter.fillRect(viewport()->rect(), palette().color(QPalette::Base));
    }
    QHeaderView::paintEvent(event);
    QPainter painter(viewport());
    painter.setPen(palette().color(QPalette::Mid));
    painter.drawLine(0, height() - 1, width(), height() - 1);
}

void TableHeader::paintSection(QPainter *painter, const QRect &rect, int section) const
{
    const QVariant alignment = model()->headerData(section, orientation(), Qt::TextAlignmentRole);
    const QRect area = withoutGaps(rect, section);
    painter->save();
    painter->fillRect(rect, palette().color(QPalette::Base));
    painter->setFont(headerFont(font()));
    painter->setPen(palette().color(QPalette::PlaceholderText));
    painter->drawText(area, alignment.isValid() ? alignment.toInt() : int(Qt::AlignLeft | Qt::AlignVCenter),
                      painter->fontMetrics().elidedText(model()->headerData(section, orientation()).toString(),
                                                        Qt::ElideRight, area.width()));
    painter->restore();
}

QRect TableHeader::contentOf(const QRect &section, int column)
{
    return withoutGaps(section, column);
}

/* === TableDelegate === */

TableDelegate::TableDelegate(int padding, QObject *parent)
    : QStyledItemDelegate(parent)
    , m_padding(padding)
{
}

QSize TableDelegate::sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    QStyleOptionViewItem cell = option;
    initStyleOption(&cell, index);
    const bool hasIcon = !cell.icon.isNull();
    const int width = hasIcon ? cell.decorationSize.width() : cell.fontMetrics.horizontalAdvance(cell.text) + ROUNDING;
    const int height = qMax(cell.fontMetrics.height(), hasIcon ? cell.decorationSize.height() : 0);
    return {leftOf(index.column()) + width + GAP, height + 2 * m_padding};
}

void TableDelegate::paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    QStyleOptionViewItem cell = option;
    initStyleOption(&cell, index);
    const QStyle *style = cell.widget->style();
    painter->save();
    style->drawPrimitive(QStyle::PE_PanelItemViewItem, &cell, painter, cell.widget);
    painter->setFont(cell.font);
    painter->setPen(textColor(cell));
    paintContent(painter, cell, index, withoutGaps(cell.rect, index.column()));
    painter->restore();
}

void TableDelegate::paintContent(QPainter *painter, const QStyleOptionViewItem &cell, const QModelIndex & /*index*/,
                                 const QRect &area) const
{
    if (!cell.icon.isNull()) {
        QRect icon(QPoint(0, 0), cell.decorationSize);
        icon.moveCenter(area.center());
        icon.moveLeft(area.left());
        cell.icon.paint(painter, icon);
        return;
    }
    painter->drawText(area, static_cast<int>(cell.displayAlignment),
                      cell.fontMetrics.elidedText(cell.text, Qt::ElideRight, area.width()));
}

QColor TableDelegate::textColor(const QStyleOptionViewItem &cell)
{
    return cell.palette.color(cell.state & QStyle::State_Selected ? QPalette::HighlightedText : QPalette::Text);
}
