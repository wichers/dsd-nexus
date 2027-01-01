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

#include <QFile>
#include <QGuiApplication>
#include <QIconEngine>
#include <QPainter>
#include <QSvgRenderer>

namespace {

/** Signs of a player are known as filled shapes; the others are outlines */
bool isFilled(const QString &name)
{
    return name == QLatin1String("play") || name == QLatin1String("pause")
        || name == QLatin1String("skip-back") || name == QLatin1String("skip-forward");
}

class IconEngine : public QIconEngine
{
public:
    IconEngine(const QString &name, QPalette::ColorRole role) : m_name(name), m_role(role) {}

    void paint(QPainter *painter, const QRect &rect, QIcon::Mode mode, QIcon::State) override
    {
        const QPalette palette = QGuiApplication::palette();
        const QColor color = mode == QIcon::Selected
            ? palette.color(QPalette::HighlightedText)
            : palette.color(mode == QIcon::Disabled ? QPalette::Disabled : QPalette::Active, m_role);
        Icons::paint(painter, rect, m_name, color);
    }

    QPixmap pixmap(const QSize &size, QIcon::Mode mode, QIcon::State state) override
    {
        QPixmap pixmap(size);
        pixmap.fill(Qt::transparent);
        QPainter painter(&pixmap);
        paint(&painter, QRect(QPoint(0, 0), size), mode, state);
        return pixmap;
    }

    QIconEngine *clone() const override { return new IconEngine(*this); }
    QString key() const override { return QStringLiteral("nexus-forge-lucide"); }
    QString iconName() override { return m_name; }

private:
    QString m_name;
    QPalette::ColorRole m_role;
};

} // namespace

QIcon Icons::icon(const QString &name, QPalette::ColorRole role)
{
    return QIcon(new IconEngine(name, role));
}

void Icons::paint(QPainter *painter, const QRect &area, const QString &name, const QColor &color)
{
    QFile file(QStringLiteral(":/lucide/%1.svg").arg(name));
    if (!file.open(QIODevice::ReadOnly)) {
        qWarning("There is no icon \"%s\"", qUtf8Printable(name));
        return;
    }
    const QByteArray colorName = color.name().toLatin1();
    QByteArray svg = file.readAll();
    svg.replace("currentColor", colorName);
    if (isFilled(name))
        svg.replace("fill=\"none\"", "fill=\"" + colorName + "\"");

    const int side = qMin(area.width(), area.height());
    QRect square(0, 0, side, side);
    square.moveCenter(area.center());
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    painter->setOpacity(painter->opacity() * color.alphaF());
    QSvgRenderer(svg).render(painter, square);
    painter->restore();
}
