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

#ifndef UI_COVERPROVIDER_H
#define UI_COVERPROVIDER_H

#include <QByteArray>
#include <QMutex>
#include <QQuickImageProvider>

/** @brief Gives the window the cover of the current album, whatever the name of the image is */
class CoverProvider : public QQuickImageProvider
{
public:
    CoverProvider() : QQuickImageProvider(QQuickImageProvider::Image) {}

    /** @param cover Contents of an image file */
    void setCover(const QByteArray &cover);

    QImage requestImage(const QString &id, QSize *size, const QSize &requestedSize) override;

private:
    QMutex m_mutex;             /* Images are requested by a thread of the window */
    QByteArray m_cover;
};

#endif // UI_COVERPROVIDER_H
