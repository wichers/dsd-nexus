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

#ifndef UI_THEME_H
#define UI_THEME_H

#include <QColor>
#include <QFont>

/** @brief Colours and measures of the window */
namespace Theme {

inline constexpr QColor ACCENT(0xe8, 0xc8, 0x4a);
inline constexpr QColor BACKGROUND(0x0d, 0x0d, 0x0d);
inline constexpr QColor PANEL(0x16, 0x16, 0x16);
inline constexpr QColor FAINT(0x2a, 0x2a, 0x2a);        ///< Large pictures in empty places
inline constexpr QColor LINE(0x33, 0x33, 0x33);
inline constexpr QColor DISABLED(0x55, 0x55, 0x55);
inline constexpr QColor MUTED(0x98, 0x93, 0x8a);
inline constexpr QColor BUTTON(0xaa, 0xaa, 0xaa);
inline constexpr QColor TEXT(0xf0, 0xed, 0xe6);
inline constexpr QColor ERROR_BACKGROUND(0xc0, 0x39, 0x2b);

inline constexpr int RADIUS = 6;

inline QFont sized(QFont font, int pixels, bool isBold = false)
{
    font.setPixelSize(pixels);
    font.setBold(isBold);
    return font;
}

} // namespace Theme

#endif // UI_THEME_H
