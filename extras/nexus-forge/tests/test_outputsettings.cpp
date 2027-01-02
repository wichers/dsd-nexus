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

#include "fixtures.h"
#include "pipeline/outputsettings.h"

#include <libdsdpipe/dsdpipe.h>

#include <QSettings>
#include <QTest>

class TestOutputSettings : public QObject
{
    Q_OBJECT
private slots:
    void init()
    {
        m_dir.reset(new QTemporaryDir);
        Fixtures::useSettings(*m_dir);
    }
    void replacesFormatsByMasks_data();
    void replacesFormatsByMasks();
    void keepsOwnMasks();

private:
    QScopedPointer<QTemporaryDir> m_dir;
};

/** The numbers that older versions saved */
void TestOutputSettings::replacesFormatsByMasks_data()
{
    QTest::addColumn<QVariant>("albumFormat");
    QTest::addColumn<QVariant>("trackFormat");
    QTest::addColumn<QString>("albumMask");
    QTest::addColumn<QString>("trackMask");
    QTest::newRow("number") << QVariant(0) << QVariant(0) << "%album%" << "%track%";
    QTest::newRow("title") << QVariant(0) << QVariant(1) << "%album%" << "%track% - %title%";
    QTest::newRow("artist") << QVariant(1) << QVariant(2) << DSDPIPE_DEFAULT_ALBUM_MASK
                            << DSDPIPE_DEFAULT_TRACK_MASK;
    QTest::newRow("unknown") << QVariant(7) << QVariant("x") << DSDPIPE_DEFAULT_ALBUM_MASK
                             << DSDPIPE_DEFAULT_TRACK_MASK;
    QTest::newRow("none") << QVariant() << QVariant() << DSDPIPE_DEFAULT_ALBUM_MASK
                          << DSDPIPE_DEFAULT_TRACK_MASK;
}

void TestOutputSettings::replacesFormatsByMasks()
{
    QFETCH(QVariant, albumFormat);
    QFETCH(QVariant, trackFormat);
    if (albumFormat.isValid()) {
        QSettings().setValue("options/default_album_format", albumFormat);
        QSettings().setValue("options/default_track_format", trackFormat);
    }
    OutputSettings::migrate();
    QTEST(OutputSettings::load().albumMask, "albumMask");
    QTEST(OutputSettings::load().trackMask, "trackMask");
    QCOMPARE(OutputSettings::load().editMasterMask, QString(DSDPIPE_DEFAULT_EDIT_MASTER_MASK));
    QVERIFY(!QSettings().contains("options/default_album_format"));
    QVERIFY(!QSettings().contains("options/default_track_format"));
}

/** With everything that the file of the settings has a meaning for */
void TestOutputSettings::keepsOwnMasks()
{
    DsdPipeParameters param;
    param.albumMask = "%albumartist%/%album%, \"100%\" [%year%]";
    param.trackMask = "@%track%; %title% \u00e9";
    param.editMasterMask = "%album%=%catalog%";
    OutputSettings::save(param);
    OutputSettings::migrate();
    OutputSettings::migrate();
    const DsdPipeParameters loaded = OutputSettings::load();
    QCOMPARE(loaded.albumMask, param.albumMask);
    QCOMPARE(loaded.trackMask, param.trackMask);
    QCOMPARE(loaded.editMasterMask, param.editMasterMask);
}

QTEST_GUILESS_MAIN(TestOutputSettings)
#include "test_outputsettings.moc"
