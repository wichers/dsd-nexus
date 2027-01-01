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

#include <QGuiApplication>
#include <QIconEngine>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QPixmap>
#include <QPolygonF>

namespace {

constexpr double GRID = 24.0;       /* The shapes are drawn on a square of this size */
const QColor DISABLED(0xa9, 0xa9, 0xa9);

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
    case Shape::Plus:
        path.addRect(10, 4, 4, 16);
        path.addRect(4, 10, 6, 4);
        path.addRect(14, 10, 6, 4);
        break;
    case Shape::Folder:
        add({{1, 4}, {9, 4}, {11, 7}, {23, 7}, {23, 21}, {1, 21}});
        break;
    case Shape::Speaker:
        add({{3, 9}, {7, 9}, {13, 4}, {13, 20}, {7, 15}, {3, 15}});
        break;
    }
    return path;
}

void drawShape(QPainter *painter, const QRectF &rect, Icons::Shape shape, const QColor &color)
{
    painter->save();
    painter->translate(rect.topLeft());
    painter->scale(rect.width() / GRID, rect.height() / GRID);
    painter->fillPath(pathOf(shape), color);
    painter->restore();
}

/** Draws the icon in the size that is needed, so that it is sharp on every screen */
class Engine : public QIconEngine
{
public:
    void paint(QPainter *painter, const QRect &rect, QIcon::Mode mode, QIcon::State state) final
    {
        const int size = qMin(rect.width(), rect.height());
        QRectF square(0, 0, size, size);
        square.moveCenter(QRectF(rect).center());
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        draw(painter, square, mode);
        painter->restore();
        Q_UNUSED(state);
    }
    QPixmap pixmap(const QSize &size, QIcon::Mode mode, QIcon::State state) final
    {
        QPixmap pixmap(size);
        pixmap.fill(Qt::transparent);
        QPainter painter(&pixmap);
        paint(&painter, QRect(QPoint(0, 0), size), mode, state);
        return pixmap;
    }

protected:
    virtual void draw(QPainter *painter, const QRectF &square, QIcon::Mode mode) const = 0;
};

class BadgeEngine : public Engine
{
public:
    BadgeEngine(Icons::Shape shape, const QColor &color) : m_shape(shape), m_color(color) {}
    BadgeEngine(const QString &letters, const QColor &color) : m_letters(letters), m_color(color) {}
    QIconEngine *clone() const override { return new BadgeEngine(*this); }

protected:
    void draw(QPainter *painter, const QRectF &square, QIcon::Mode mode) const override
    {
        const double size = square.width();
        const QColor color = mode == QIcon::Disabled ? DISABLED : m_color;
        QLinearGradient gradient(square.topLeft(), square.bottomLeft());
        gradient.setColorAt(0, color.lighter(115));
        gradient.setColorAt(1, color);
        painter->setPen(Qt::NoPen);
        painter->setBrush(gradient);
        if (m_letters.isEmpty()) {
            painter->drawEllipse(square);
            const double margin = size * 0.23;
            drawShape(painter, square.adjusted(margin, margin, -margin, -margin), m_shape, Qt::white);
            return;
        }
        painter->drawRoundedRect(square, size * 0.19, size * 0.19);
        QFont font = QGuiApplication::font();
        font.setPixelSize(qMax(1, qRound(size * 0.4)));
        font.setBold(true);
        painter->setFont(font);
        painter->setPen(Qt::white);
        painter->drawText(square, Qt::AlignCenter, m_letters);
    }

private:
    Icons::Shape m_shape = Icons::Shape::Play;
    QString m_letters;              ///< Instead of the shape
    QColor m_color;
};

class PlainEngine : public Engine
{
public:
    /** @param color Invalid for that of text */
    PlainEngine(Icons::Shape shape, const QColor &color) : m_shape(shape), m_color(color) {}
    QIconEngine *clone() const override { return new PlainEngine(*this); }

protected:
    void draw(QPainter *painter, const QRectF &square, QIcon::Mode mode) const override
    {
        drawShape(painter, square, m_shape, m_color.isValid() ? m_color : textColor(mode));
    }

private:
    static QColor textColor(QIcon::Mode mode)
    {
        const QPalette palette = QGuiApplication::palette();
        if (mode == QIcon::Disabled)
            return palette.color(QPalette::Disabled, QPalette::Text);
        return palette.color(mode == QIcon::Selected ? QPalette::HighlightedText : QPalette::Text);
    }

    Icons::Shape m_shape;
    QColor m_color;
};

} // namespace

QIcon Icons::badge(Shape shape, const QColor &color)
{
    return QIcon(new BadgeEngine(shape, color));
}

QIcon Icons::badge(const QString &letters, const QColor &color)
{
    return QIcon(new BadgeEngine(letters, color));
}

QIcon Icons::plain(Shape shape, const QColor &color)
{
    return QIcon(new PlainEngine(shape, color));
}

QIcon Icons::text(Shape shape)
{
    return QIcon(new PlainEngine(shape, QColor()));
}
