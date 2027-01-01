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

#ifndef UI_ICONS_H
#define UI_ICONS_H

#include <QIcon>
#include <QPalette>

/**
 * @brief The signs of the window, from icons/lucide
 *
 * They are drawn in a colour of the palette at the moment they are painted, so they follow a change
 * between light and dark.
 */
namespace Icons {

/**
 * @param name File without its extension
 * @param role Colour of the place where the icon is shown
 */
QIcon icon(const QString &name, QPalette::ColorRole role = QPalette::ButtonText);

void paint(QPainter *painter, const QRect &area, const QString &name, const QColor &color);

} // namespace Icons

#endif // UI_ICONS_H
