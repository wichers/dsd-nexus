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

#include <QAbstractButton>
#include <QColor>
#include <QImage>
#include <QLabel>
#include <QSlider>

/** @brief Plain text of a few lines at most, which ends in "..." if it does not fit */
class ElidedLabel : public QLabel
{
    Q_OBJECT

public:
    ElidedLabel(int maximumLines, const QColor &color, QWidget *parent = nullptr);

    int heightForWidth(int width) const override;
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return sizeHint(); }

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    QStringList linesFor(int width) const;

    int m_maximumLines;
    QColor m_color;
};

/** @brief A large picture with a text below it, in the middle of a place that can be clicked everywhere */
class HintButton : public QAbstractButton
{
    Q_OBJECT

public:
    explicit HintButton(QWidget *parent = nullptr);

    QSize sizeHint() const override { return QSize(400, 200); }

protected:
    void paintEvent(QPaintEvent *event) override;
};

/** @brief The cover of an album, or a speaker if there is none */
class CoverView : public QWidget
{
    Q_OBJECT

public:
    using QWidget::QWidget;

    /** @param file Contents of an image file */
    void setCover(const QByteArray &file);

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    QByteArray m_file;
    QImage m_image;
};

/** @brief A horizontal slider that goes to the place of a click */
class JumpSlider : public QSlider
{
    Q_OBJECT

public:
    enum class Handle { Always, UnderMouse };

    explicit JumpSlider(Handle handle, QWidget *parent = nullptr);

signals:
    /** @brief The user moved it; setValue() does not send this */
    void moved(int value);

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    Handle m_handle;
};

#endif // UI_WIDGETS_H
