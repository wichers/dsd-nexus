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

#include "coverview.h"

#include <QBuffer>
#include <QImageReader>
#include <QPainter>

namespace {

constexpr QSize LARGEST_COVER(1120, 1120);

} // namespace

void CoverView::setCover(const QByteArray &file)
{
    if (file == m_file)
        return;                 /* The tracks of an album have the same cover */
    m_file = file;
    QBuffer buffer(&m_file);
    QImageReader reader(&buffer);
    reader.setAutoTransform(true);
    /* Scans of booklets can be much larger than the window */
    const QSize size = reader.size();
    if (size.width() > LARGEST_COVER.width() || size.height() > LARGEST_COVER.height())
        reader.setScaledSize(size.scaled(LARGEST_COVER, Qt::KeepAspectRatio));
    m_image = reader.read();
    update();
}

void CoverView::paintEvent(QPaintEvent * /*event*/)
{
    QPainter painter(this);
    const QSize shape = m_image.isNull() ? QSize(1, 1) : m_image.size();
    QRect area(QPoint(0, 0), shape.scaled(size(), Qt::KeepAspectRatio));
    area.moveCenter(rect().center());
    if (m_image.isNull()) {
        paintMissing(painter, area);
        return;
    }
    painter.drawImage(area, m_image.scaled(area.size() * devicePixelRatio(), Qt::IgnoreAspectRatio,
                                           Qt::SmoothTransformation));
}
