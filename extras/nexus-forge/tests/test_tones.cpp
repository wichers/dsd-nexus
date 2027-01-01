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

#include "ui/tones.h"

#include <QPalette>
#include <QTest>

class TestTones : public QObject
{
    Q_OBJECT
private slots:
    void keepsAccentWithoutFocus();
};

/** Tables draw with the inactive colours while something else has the focus. On Windows, that highlight is grey. */
void TestTones::keepsAccentWithoutFocus()
{
    QPalette palette;
    palette.setColor(QPalette::Base, Qt::white);
    palette.setColor(QPalette::Highlight, QColor(0x00, 0x78, 0xd7));
    palette.setColor(QPalette::Inactive, QPalette::Highlight, QColor(0xf0, 0xf0, 0xf0));
    palette.setCurrentColorGroup(QPalette::Active);
    const QColor active = toneColor(Tone::Accent, palette);
    palette.setCurrentColorGroup(QPalette::Inactive);
    QCOMPARE(toneColor(Tone::Accent, palette), active);
}

QTEST_MAIN(TestTones)
#include "test_tones.moc"
