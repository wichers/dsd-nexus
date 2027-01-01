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

#include <QColor>
#include <QIcon>

/**
 * @brief The icons of the window, drawn by the program
 *
 * Those of Nexus Forge have a licence of their own and need the SVG plugin of Qt.
 */
namespace Icons {

enum class Shape { Play, Pause, Stop, Previous, Next, Plus, Folder, Speaker };

/** @brief A white shape on a round badge */
QIcon badge(Shape shape, const QColor &color);
/** @brief A few white letters on a square badge */
QIcon badge(const QString &letters, const QColor &color);
/** @brief Only the shape, in a colour of its own */
QIcon plain(Shape shape, const QColor &color);
/** @brief Only the shape, in the colour that text has in the palette of the program */
QIcon text(Shape shape);

} // namespace Icons

#endif // UI_ICONS_H
