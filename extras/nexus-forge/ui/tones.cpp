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

#include "tones.h"

#include <cmath>

namespace {

constexpr double READABLE_CONTRAST = 4.5;

/** Relative luminance as in the Web Content Accessibility Guidelines */
double luminance(const QColor &color)
{
    const auto linear = [](double value) {
        return value <= 0.04045 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4);
    };
    return 0.2126 * linear(color.redF()) + 0.7152 * linear(color.greenF())
        + 0.0722 * linear(color.blueF());
}

double contrast(const QColor &a, const QColor &b)
{
    const double first = luminance(a);
    const double second = luminance(b);
    return (qMax(first, second) + 0.05) / (qMin(first, second) + 0.05);
}

/** The highlight colour of the system is meant for areas, and can be too dark for a text */
QColor readable(QColor color, const QColor &background, bool isDark)
{
    for (int i = 0; i < 20 && contrast(color, background) < READABLE_CONTRAST; ++i) {
        const float lightness = color.lightnessF() + (isDark ? 0.04f : -0.04f);
        color.setHslF(color.hslHueF(), color.hslSaturationF(), qBound(0.0f, lightness, 1.0f));
    }
    return color;
}

} // namespace

QColor toneColor(Tone tone, const QPalette &palette)
{
    const QColor base = palette.color(QPalette::Base);
    const bool isDark = base.lightness() < 128;
    switch (tone) {
    case Tone::Normal:  break;
    case Tone::Muted:   return palette.color(QPalette::PlaceholderText);
    /* The inactive one can be grey, and tables use that while something else has the focus */
    case Tone::Accent:  return readable(palette.color(QPalette::Active, QPalette::Highlight), base, isDark);
    case Tone::Good:    return isDark ? QColor(0x7f, 0xd0, 0x95) : QColor(0x1c, 0x6e, 0x39);
    case Tone::Warning: return isDark ? QColor(0xf0, 0xb3, 0x5c) : QColor(0x8a, 0x53, 0x00);
    case Tone::Bad:     return isDark ? QColor(0xff, 0x8a, 0x80) : QColor(0xb3, 0x26, 0x1e);
    }
    return palette.color(QPalette::Text);
}
