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

#include "primarybutton.h"

#include <QPainter>

PrimaryButton::PrimaryButton(const QString &text, QWidget *parent)
    : QPushButton(text, parent)
{
    QFont bold = font();
    bold.setWeight(QFont::DemiBold);
    setFont(bold);
    setDefault(true);
    setAttribute(Qt::WA_Hover);
}

/** Styles mix the colour of a button with others, which can make its text hard to read */
void PrimaryButton::paintEvent(QPaintEvent *event)
{
    constexpr double RADIUS = 4.0;

    if (!isEnabled()) {
        QPushButton::paintEvent(event);
        return;
    }
    QColor area = palette().color(QPalette::Active, QPalette::Highlight);
    if (isDown())
        area = area.darker(115);
    else if (underMouse())
        area = area.lighter(110);
    const QColor textColor = palette().color(QPalette::Active, QPalette::HighlightedText);

    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(area);
    painter.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), RADIUS, RADIUS);
    if (hasFocus()) {
        painter.setPen(textColor);
        painter.setBrush(Qt::NoBrush);
        painter.drawRoundedRect(QRectF(rect()).adjusted(2.5, 2.5, -2.5, -2.5), RADIUS - 1, RADIUS - 1);
    }
    painter.setPen(textColor);
    painter.drawText(rect(), Qt::AlignCenter | Qt::TextShowMnemonic, text());
}
