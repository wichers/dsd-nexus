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

#ifndef UI_SLIMBAR_H
#define UI_SLIMBAR_H

#include <QProgressBar>

/** @brief A progress bar from 0 to 100 without a text, for next to texts that have the number */
class SlimBar : public QProgressBar
{
    Q_OBJECT

public:
    explicit SlimBar(QWidget *parent = nullptr);

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

    /** @brief Draw such a bar elsewhere */
    static void paint(QPainter *painter, const QRect &area, double percent, const QColor &done, QColor rest);

protected:
    void paintEvent(QPaintEvent *event) override;
};

#endif // UI_SLIMBAR_H
