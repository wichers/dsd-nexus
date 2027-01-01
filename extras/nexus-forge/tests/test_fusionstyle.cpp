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

#include "ui/fusionstyle.h"

#include <QAbstractButton>
#include <QApplication>
#include <QCheckBox>
#include <QImage>
#include <QRadioButton>
#include <QStyleOptionButton>
#include <QTest>

#include <utility>

class TestFusionStyle : public QObject
{
    Q_OBJECT
private slots:
    void init() { m_palette = QApplication::palette(); }
    void cleanup() { QApplication::setPalette(m_palette); }
    void showsWhichButtonIsChosen_data();
    void showsWhichButtonIsChosen();

private:
    /** Lightness of the darkest and the lightest spot inside the box of a button */
    static std::pair<int, int> insideOf(QAbstractButton &button, QStyle::SubElement box)
    {
        constexpr int OUTLINE = 4;
        button.setStyle(QApplication::style());
        button.resize(button.sizeHint());
        QStyleOptionButton option;
        option.initFrom(&button);
        const QRect inside = button.style()->subElementRect(box, &option, &button)
                                 .adjusted(OUTLINE, OUTLINE, -OUTLINE, -OUTLINE);
        const QImage image = button.grab(inside).toImage();
        std::pair<int, int> range(255, 0);
        for (int y = 0; y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x) {
                const int lightness = image.pixelColor(x, y).lightness();
                range = {qMin(range.first, lightness), qMax(range.second, lightness)};
            }
        }
        return range;
    }

    QPalette m_palette;
};

void TestFusionStyle::showsWhichButtonIsChosen_data()
{
    QTest::addColumn<QColor>("accent");
    QTest::newRow("dark accent") << QColor(0x00, 0x78, 0xd7);
    QTest::newRow("light accent") << QColor(0xff, 0xd0, 0x80);
}

/** These are the palettes that Qt has on Windows with dark colours */
void TestFusionStyle::showsWhichButtonIsChosen()
{
    QFETCH(QColor, accent);
    const QColor base(0x2d, 0x2d, 0x2d);
    QPalette dark;
    dark.setColor(QPalette::Base, base);
    dark.setColor(QPalette::Window, QColor(0x1e, 0x1e, 0x1e));
    dark.setColor(QPalette::Text, Qt::white);
    dark.setColor(QPalette::PlaceholderText, QColor(0x98, 0x98, 0x98));
    QPalette filled = dark;
    filled.setColor(QPalette::Base, accent);
    QApplication::setPalette(dark);
    QApplication::setPalette(filled, "QRadioButton");
    QApplication::setPalette(filled, "QCheckBox");

    QRadioButton radio;
    QCheckBox check;
    const std::pair<int, int> empty(base.lightness(), base.lightness());
    QCOMPARE(insideOf(radio, QStyle::SE_RadioButtonIndicator), empty);
    QCOMPARE(insideOf(check, QStyle::SE_CheckBoxIndicator), empty);
    radio.setChecked(true);
    check.setChecked(true);
    QVERIFY(insideOf(radio, QStyle::SE_RadioButtonIndicator).second > base.lightness() + 60);
    QVERIFY(insideOf(check, QStyle::SE_CheckBoxIndicator).second > base.lightness() + 60);
}

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    QApplication::setStyle(new FusionStyle);
    TestFusionStyle test;
    return QTest::qExec(&test, argc, argv);
}
#include "test_fusionstyle.moc"
