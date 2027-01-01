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

#ifndef UI_WIDGETS_H
#define UI_WIDGETS_H

#include <QImage>
#include <QLabel>
#include <QSlider>

/** @brief A line of plain text that ends in "..." if it does not fit */
class ElidedLabel : public QLabel
{
    Q_OBJECT

public:
    explicit ElidedLabel(QWidget *parent = nullptr);

protected:
    void paintEvent(QPaintEvent *event) override;
};

/** @brief A square with a picture, as high as the space that it gets */
class CoverView : public QWidget
{
    Q_OBJECT

public:
    explicit CoverView(QWidget *parent = nullptr);

    /** @param file Contents of an image file; without a picture in it, the widget is hidden */
    void setCover(const QByteArray &file);

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    QByteArray m_file;
    QImage m_image;
};

/** @brief A horizontal slider that goes to the place of a click */
class JumpSlider : public QSlider
{
    Q_OBJECT

public:
    explicit JumpSlider(QWidget *parent = nullptr);

signals:
    /** @brief The user moved it; setValue() does not send this */
    void moved(int value);
};

#endif // UI_WIDGETS_H
