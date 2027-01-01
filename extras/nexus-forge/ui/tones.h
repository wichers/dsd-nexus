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

#ifndef UI_TONES_H
#define UI_TONES_H

#include <QPalette>

/** @brief Meaning of a text, which its colour shows besides its words */
enum class Tone { Normal, Muted, Accent, Good, Warning, Bad };

/** @brief A colour that can be read on the base and window colours of a palette, light or dark */
QColor toneColor(Tone tone, const QPalette &palette);

#endif // UI_TONES_H
