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

#ifndef UI_TABLEPARTS_H
#define UI_TABLEPARTS_H

#include <QHeaderView>
#include <QStyledItemDelegate>

/* The looks that the tables of the window share: room between the columns, and the first column below
   the texts of the page */

/** @brief Names of the columns */
class TableHeader : public QHeaderView
{
    Q_OBJECT

public:
    explicit TableHeader(QWidget *parent = nullptr);

    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;
    void paintSection(QPainter *painter, const QRect &rect, int section) const override;
    QSize sectionSizeFromContents(int section) const override;
    /** @brief The part of a section that is above the contents of the cells */
    static QRect contentOf(const QRect &section, int column);
};

/** @brief Draws cells with a text or an icon */
class TableDelegate : public QStyledItemDelegate
{
    Q_OBJECT

public:
    /** @param padding Above and below the content of a row */
    explicit TableDelegate(int padding, QObject *parent = nullptr);

    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override;
    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override;

protected:
    /** @param area The part of the cell that is meant for content */
    virtual void paintContent(QPainter *painter, const QStyleOptionViewItem &cell, const QModelIndex &index,
                              const QRect &area) const;
    static QColor textColor(const QStyleOptionViewItem &cell);

private:
    int m_padding;
};

#endif // UI_TABLEPARTS_H
