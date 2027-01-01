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

#ifndef WIDGETS_COVERVIEW_H
#define WIDGETS_COVERVIEW_H

#include <QImage>
#include <QWidget>

/** @brief The cover of an album, as large as the widget allows */
class CoverView : public QWidget
{
    Q_OBJECT

public:
    using QWidget::QWidget;

    /** @param file Contents of an image file; the cover is missing if it cannot be read */
    void setCover(const QByteArray &file);

protected:
    void paintEvent(QPaintEvent *event) override;
    /** @brief Draw what takes the place of a missing cover */
    virtual void paintMissing(QPainter &painter, const QRect &area) = 0;

private:
    QByteArray m_file;
    QImage m_image;
};

#endif // WIDGETS_COVERVIEW_H
