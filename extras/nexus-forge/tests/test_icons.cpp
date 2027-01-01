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

#include "ui/icons.h"

#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QIcon>
#include <QImage>
#include <QRegularExpression>
#include <QTest>

/** The signs in the window */
class TestIcons : public QObject
{
    Q_OBJECT
private slots:
    void drawsEveryIcon();
    void followsThePalette();
    void reportsMissingIcon();

private:
    static QColor colorOf(const QIcon &icon, QIcon::Mode mode = QIcon::Normal);
};

/** The colour of the pixel that is covered most; transparent if nothing is drawn */
QColor TestIcons::colorOf(const QIcon &icon, QIcon::Mode mode)
{
    const QImage image = icon.pixmap(QSize(48, 48), 1.0, mode).toImage();
    QColor result(0, 0, 0, 0);
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const QColor color = image.pixelColor(x, y);
            if (color.alpha() > result.alpha())
                result = color;
        }
    }
    return result;
}

void TestIcons::drawsEveryIcon()
{
    const QFileInfoList files = QDir(":/lucide").entryInfoList();
    QVERIFY(!files.isEmpty());
    for (const QFileInfo &file : files)
        QVERIFY2(colorOf(Icons::icon(file.baseName())).alpha() > 200, qPrintable(file.fileName()));
}

/** An icon that exists already changes with the colours of the system */
void TestIcons::followsThePalette()
{
    const QPalette before = QGuiApplication::palette();
    const QIcon icon = Icons::icon("square");
    for (const QColor &color : {QColor(0x10, 0x20, 0x30), QColor(0xf0, 0xe0, 0xd0)}) {
        QPalette palette;
        palette.setColor(QPalette::ButtonText, color);
        palette.setColor(QPalette::HighlightedText, QColor(0x00, 0xff, 0x00));
        palette.setColor(QPalette::Disabled, QPalette::ButtonText, QColor(0xff, 0x00, 0x00));
        QGuiApplication::setPalette(palette);
        QCOMPARE(colorOf(icon).rgb(), color.rgb());
        QCOMPARE(colorOf(icon, QIcon::Disabled).rgb(), QColor(0xff, 0x00, 0x00).rgb());
        QCOMPARE(colorOf(icon, QIcon::Selected).rgb(), QColor(0x00, 0xff, 0x00).rgb());
    }
    QGuiApplication::setPalette(before);
}

/** The tests of the window rely on this to find a wrong name */
void TestIcons::reportsMissingIcon()
{
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression("There is no icon \"missing\""));
    QCOMPARE(colorOf(Icons::icon("missing")).alpha(), 0);
}

QTEST_MAIN(TestIcons)
#include "test_icons.moc"
