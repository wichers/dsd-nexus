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

#include "slimbar.h"
#include "tones.h"

#include <QPainter>
#include <QPainterPath>

namespace {

constexpr int HEIGHT = 6;

} // namespace

SlimBar::SlimBar(QWidget *parent)
    : QProgressBar(parent)
{
    setRange(0, 100);
    setValue(0);
    setTextVisible(false);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

QSize SlimBar::sizeHint() const
{
    return {120, HEIGHT};
}

QSize SlimBar::minimumSizeHint() const
{
    return {30, HEIGHT};
}

void SlimBar::paint(QPainter *painter, const QRect &area, double percent, const QColor &done, QColor rest)
{
    rest.setAlphaF(0.2f);
    const double radius = area.height() / 2.0;
    QPainterPath path;
    path.addRoundedRect(area, radius, radius);
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    painter->fillPath(path, rest);
    painter->setClipRect(QRectF(area.left(), area.top(), area.width() * percent / 100.0, area.height()),
                         Qt::IntersectClip);
    painter->fillPath(path, done);
    painter->restore();
}

void SlimBar::paintEvent(QPaintEvent * /*event*/)
{
    QPainter painter(this);
    paint(&painter, rect(), value(), toneColor(Tone::Accent, palette()), palette().color(QPalette::WindowText));
}
