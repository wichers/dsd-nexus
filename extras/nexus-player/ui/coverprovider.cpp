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

#include "coverprovider.h"

#include <QBuffer>
#include <QImageReader>

void CoverProvider::setCover(const QByteArray &cover)
{
    QMutexLocker locker(&m_mutex);
    m_cover = cover;
}

QImage CoverProvider::requestImage(const QString &, QSize *size, const QSize &requestedSize)
{
    QByteArray cover;
    {
        QMutexLocker locker(&m_mutex);
        cover = m_cover;
    }

    QBuffer buffer(&cover);
    QImageReader reader(&buffer);
    reader.setAutoTransform(true);
    const QSize original = reader.size();
    if (size)
        *size = original;
    /* Scans of booklets can be much larger than the window */
    if (requestedSize.isValid() && original.isValid())
        reader.setScaledSize(original.scaled(requestedSize, Qt::KeepAspectRatio));
    return reader.read();
}
