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

#include "fusionstyle.h"

#include <QGuiApplication>
#include <QStyleOption>

FusionStyle::FusionStyle()
    : QProxyStyle(QStringLiteral("Fusion"))
{
}

void FusionStyle::drawPrimitive(PrimitiveElement element, const QStyleOption *option, QPainter *painter,
                                const QWidget *widget) const
{
    const bool isBox = element == PE_IndicatorCheckBox || element == PE_IndicatorItemViewItemCheck
        || element == PE_IndicatorRadioButton;
    const QColor base = QGuiApplication::palette().color(option->palette.currentColorGroup(), QPalette::Base);
    if (!isBox || base.lightness() >= 128) {
        QProxyStyle::drawPrimitive(element, option, painter, widget);
        return;
    }
    /* Fusion makes the outline darker than this colour */
    const auto *button = qstyleoption_cast<const QStyleOptionButton *>(option);
    QStyleOptionButton lighter = button ? *button : QStyleOptionButton();
    lighter.QStyleOption::operator=(*option);
    lighter.palette.setColor(QPalette::Window, option->palette.color(QPalette::PlaceholderText));
    /* On Windows, the palette of a button has the accent colour here, chosen or not */
    lighter.palette.setColor(QPalette::Base, base);
    QProxyStyle::drawPrimitive(element == PE_IndicatorItemViewItemCheck ? PE_IndicatorCheckBox : element,
                               &lighter, painter, widget);
}
