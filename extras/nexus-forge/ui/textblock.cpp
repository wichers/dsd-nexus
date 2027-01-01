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

#include "textblock.h"

#include <QEvent>
#include <QGuiApplication>

TextBlock::TextBlock(QWidget *parent, Tone tone)
    : QLabel(parent)
    , m_tone(tone)
{
    setTextFormat(Qt::PlainText);       /* Texts can come from a disc */
    setTextInteractionFlags(Qt::TextSelectableByMouse);
    setWordWrap(true);
    updateColor();
}

void TextBlock::setTone(Tone tone)
{
    m_tone = tone;
    updateColor();
}

void TextBlock::changeEvent(QEvent *event)
{
    QLabel::changeEvent(event);
    /* Also sent for the colour that is set here, which does not change again */
    if (event->type() == QEvent::PaletteChange)
        updateColor();
}

void TextBlock::updateColor()
{
    const QPalette system = QGuiApplication::palette();
    const QColor color = m_tone == Tone::Normal ? system.color(QPalette::Active, QPalette::WindowText)
                                                : toneColor(m_tone, system);
    if (palette().color(QPalette::Active, QPalette::WindowText) == color)
        return;
    QPalette colors;
    colors.setColor(QPalette::WindowText, color);
    setPalette(colors);
}
