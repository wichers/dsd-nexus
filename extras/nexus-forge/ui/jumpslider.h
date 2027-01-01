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

#ifndef WIDGETS_JUMPSLIDER_H
#define WIDGETS_JUMPSLIDER_H

#include <QSlider>

/**
 * @brief A horizontal slider that goes to the place of a click
 *
 * Its palette has the colours: Highlight up to the handle, and Mid behind it.
 */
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

#endif // WIDGETS_JUMPSLIDER_H
