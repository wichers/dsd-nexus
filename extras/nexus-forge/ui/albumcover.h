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

#ifndef UI_ALBUMCOVER_H
#define UI_ALBUMCOVER_H

#include "coverview.h"

struct Album;
struct DiscInfo;

/** @brief Name of the icon that stands for an album without a cover */
QString missingCoverIcon(const DiscInfo &disc);

/** @brief The cover of an album, or a sign for what it comes from */
class AlbumCover : public CoverView
{
    Q_OBJECT

public:
    using CoverView::CoverView;

    void setAlbum(const Album &album);
    void setDisc(const DiscInfo &disc);

protected:
    void paintMissing(QPainter &painter, const QRect &area) override;

private:
    QString m_icon;
};

#endif // UI_ALBUMCOVER_H
