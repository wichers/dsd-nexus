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

#include "icons.h"
#include "theme.h"

#include <QIconEngine>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QPolygonF>

namespace {

constexpr double GRID = 24.0;       /* The shapes are drawn on a square of this size */

QPainterPath pathOf(Icons::Shape shape)
{
    using Icons::Shape;
    QPainterPath path;
    const auto add = [&path](const QPolygonF &polygon) {
        path.addPolygon(polygon);
        path.closeSubpath();
    };
    switch (shape) {
    case Shape::Play:
        add({{7, 4}, {20, 12}, {7, 20}});
        break;
    case Shape::Pause:
        path.addRect(6, 4, 4, 16);
        path.addRect(14, 4, 4, 16);
        break;
    case Shape::Stop:
        path.addRect(5, 5, 14, 14);
        break;
    case Shape::Previous:
        path.addRect(4, 5, 3, 14);
        add({{20, 5}, {8, 12}, {20, 19}});
        break;
    case Shape::Next:
        path.addRect(17, 5, 3, 14);
        add({{4, 5}, {16, 12}, {4, 19}});
        break;
    case Shape::Speaker:
        add({{3, 9}, {7, 9}, {13, 4}, {13, 20}, {7, 15}, {3, 15}});
        break;
    }
    return path;
}

/** Draws the icon in the size that is needed, so that it is sharp on every screen */
class Engine : public QIconEngine
{
public:
    Engine(Icons::Shape shape, const QColor &color, const QColor &hovered)
        : m_shape(shape), m_color(color), m_hovered(hovered) {}
    QIconEngine *clone() const override { return new Engine(*this); }

    void paint(QPainter *painter, const QRect &rect, QIcon::Mode mode, QIcon::State /*state*/) override
    {
        const int size = qMin(rect.width(), rect.height());
        QRectF square(0, 0, size, size);
        square.moveCenter(QRectF(rect).center());
        Icons::draw(painter, square, m_shape,
                    mode == QIcon::Disabled ? Theme::DISABLED : mode == QIcon::Active ? m_hovered : m_color);
    }
    QPixmap pixmap(const QSize &size, QIcon::Mode mode, QIcon::State state) override
    {
        QPixmap pixmap(size);
        pixmap.fill(Qt::transparent);
        QPainter painter(&pixmap);
        paint(&painter, QRect(QPoint(0, 0), size), mode, state);
        return pixmap;
    }

private:
    Icons::Shape m_shape;
    QColor m_color;
    QColor m_hovered;
};

} // namespace

QIcon Icons::icon(Shape shape, const QColor &color, const QColor &hovered)
{
    return QIcon(new Engine(shape, color, hovered));
}

void Icons::draw(QPainter *painter, const QRectF &rect, Shape shape, const QColor &color)
{
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    painter->translate(rect.topLeft());
    painter->scale(rect.width() / GRID, rect.height() / GRID);
    painter->fillPath(pathOf(shape), color);
    painter->restore();
}
