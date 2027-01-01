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

#include "albumcover.h"
#include "icons.h"
#include "pipeline/album.h"

#include <libdsdpipe/dsdpipe.h>

#include <QPainter>

QString missingCoverIcon(const DiscInfo &disc)
{
    const bool isFile = disc.sourceType == DSDPIPE_SOURCE_DSF || disc.sourceType == DSDPIPE_SOURCE_DSDIFF;
    return isFile ? QStringLiteral("file-music") : QStringLiteral("disc-3");
}

void AlbumCover::setAlbum(const Album &album)
{
    setDisc(album.disc());
    setCover(album.cover());
}

void AlbumCover::setDisc(const DiscInfo &disc)
{
    m_icon = missingCoverIcon(disc);
    setCover(disc.cover);
    update();
}

void AlbumCover::paintMissing(QPainter &painter, const QRect &area)
{
    painter.fillRect(area, palette().color(QPalette::Window));
    const int margin = area.width() * 3 / 10;
    Icons::paint(&painter, area.adjusted(margin, margin, -margin, -margin), m_icon,
                 palette().color(QPalette::PlaceholderText));
}
