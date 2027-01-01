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
#include "pipeline/disclibrary.h"
#include "pipeline/discsource.h"
#include "pipeline/outputsettings.h"

#include <libdsdpipe/dsdpipe.h>

#include <QAbstractItemModelTester>
#include <QDir>
#include <QSignalSpy>
#include <QTest>

using namespace Fixtures;

class TestDiscLibrary : public QObject
{
    Q_OBJECT
private slots:
    void init()
    {
        m_dir.reset(new QTemporaryDir);
        useSettings(*m_dir);
        m_settings = DsdPipeParameters();
        m_settings.outputFormats = DSD_FORMAT_DSF;
        m_settings.outputDir = m_dir->filePath("out");
    }
    void opensSeveralFiles();
    void readsUnreadableFilesAgain();
    void keepsChoicesOfEachAlbum();
    void offersOnlyExistingAreas();
    void startsWithPreferredArea();
    void convertsBothAreas();
    void searchesFolders();
    void convertsNothingWithoutTracks();
    void hasCovers();
    void joinsLooseFiles();
    void keepsOtherFilesApart();
    void followsCopy();
    void closesWhileReading();

private:
    QScopedPointer<QTemporaryDir> m_dir;
    DsdPipeParameters m_settings;

    static bool isRead(const DiscLibrary &library)
    {
        for (int row = 0; row < library.count(); ++row) {
            if (library.at(row).state == Album::Reading)
                return false;
        }
        return library.count() > 0;
    }
};

void TestDiscLibrary::opensSeveralFiles()
{
    const QString first = writeDisc(*m_dir, "a.iso");
    const QString bad = writeGarbage(*m_dir, "bad.iso");
    const QString second = writeDisc(*m_dir, "b.iso");

    DiscLibrary library;
    const QAbstractItemModelTester tester(&library);
    QSignalSpy opened(&library, &DiscLibrary::opened);
    library.openPaths({first, bad, second, first});
    QTRY_VERIFY(isRead(library));

    /* The double one is not in the list again */
    QCOMPARE(library.count(), 3);
    QCOMPARE(opened.count(), 1);
    QCOMPARE(opened.first().first().value<QList<int>>(),
             (QList<int>{library.at(0).id, library.at(1).id, library.at(2).id}));
    QCOMPARE(library.at(0).name(), QString("Test album"));
    QCOMPARE(library.at(0).path(), first);
    QCOMPARE(library.at(1).state, Album::Unreadable);
    QCOMPARE(library.at(1).name(), QString("bad.iso"));
    QVERIFY(!library.at(1).error.isEmpty());

    QVERIFY(library.at(1).tasks(m_settings).isEmpty());
    const QList<DsdPipeParameters> tasks = library.at(2).tasks(m_settings);
    QCOMPARE(tasks.size(), 1);
    QCOMPARE(tasks.first().source, second);
    QCOMPARE(tasks.first().outputFormats, uint32_t(DSD_FORMAT_DSF));
    QCOMPARE(tasks.first().outputDir, m_settings.outputDir);
    QCOMPARE(tasks.first().disc.title, QString("Test album"));
    QCOMPARE(tasks.first().selectedTrackCount(), 2);

    /* A file that is open already is found, and its choices stay */
    library.chooseTrack(library.at(0).id, 0, false);
    library.openPaths({first});
    QTRY_COMPARE(opened.count(), 2);
    QCOMPARE(opened.last().first().value<QList<int>>(), QList<int>{library.at(0).id});
    QCOMPARE(library.count(), 3);
    QCOMPARE(library.at(0).tasks(m_settings).first().selectedTrackCount(), 1);

    library.close({library.at(0).id, library.at(1).id});
    QCOMPARE(library.count(), 1);
    QCOMPARE(library.at(0).path(), second);
}

void TestDiscLibrary::readsUnreadableFilesAgain()
{
    const QString path = writeGarbage(*m_dir, "a.iso");
    DiscLibrary library;
    library.openPaths({path});
    QTRY_VERIFY(isRead(library));
    QCOMPARE(library.at(0).state, Album::Unreadable);

    writeDisc(*m_dir, "a.iso");
    library.openPaths({path});
    QTRY_COMPARE(library.at(0).state, Album::Ready);
    QCOMPARE(library.count(), 1);
    QVERIFY(library.at(0).error.isEmpty());

    writeGarbage(*m_dir, "a.iso");
    library.readAgain(library.at(0).id);
    QTRY_COMPARE(library.at(0).state, Album::Unreadable);
}

void TestDiscLibrary::keepsChoicesOfEachAlbum()
{
    Disc disc;
    disc.multichannelTracks = 3;
    DiscLibrary library;
    library.openPaths({writeDisc(*m_dir, "a.iso", disc), writeDisc(*m_dir, "b.iso", disc)});
    QTRY_VERIFY(isRead(library));
    const int first = library.at(0).id;
    const int second = library.at(1).id;

    library.chooseTrack(first, 0, false);
    library.chooseAreas(second, {DSDPIPE_CHANNEL_MULTICHANNEL});
    QCOMPARE(library.at(1).shownTracks().size(), 3);
    library.chooseTrack(second, 2, false);

    const DsdPipeParameters stereo = library.at(0).tasks(m_settings).first();
    QCOMPARE(stereo.channelType, int(DSDPIPE_CHANNEL_STEREO));
    QCOMPARE(stereo.selectedTrackCount(), 1);
    QVERIFY(stereo.isTrackSelected(2));
    const DsdPipeParameters multichannel = library.at(1).tasks(m_settings).first();
    QCOMPARE(multichannel.channelType, int(DSDPIPE_CHANNEL_MULTICHANNEL));
    QCOMPARE(multichannel.selectedTrackCount(), 2);
    QVERIFY(!multichannel.isTrackSelected(3));

    /* The other area does not change those of the first */
    library.chooseAreas(first, {DSDPIPE_CHANNEL_MULTICHANNEL});
    library.chooseAreas(first, {DSDPIPE_CHANNEL_STEREO});
    QCOMPARE(library.at(0).shownTracks().first().isChosen, false);
}

void TestDiscLibrary::offersOnlyExistingAreas()
{
    Disc disc;
    disc.stereoTracks = 0;
    disc.multichannelTracks = 1;
    DiscLibrary library;
    library.openPaths({writeDisc(*m_dir, "a.iso", disc)});
    QTRY_VERIFY(isRead(library));
    QCOMPARE(library.at(0).areas(), QList<int>{DSDPIPE_CHANNEL_MULTICHANNEL});
    QCOMPARE(library.at(0).tasks(m_settings).first().channelType, int(DSDPIPE_CHANNEL_MULTICHANNEL));
}

void TestDiscLibrary::startsWithPreferredArea()
{
    OutputSettings::setPreferredArea(DSDPIPE_CHANNEL_MULTICHANNEL);
    Disc both;
    both.multichannelTracks = 1;
    DiscLibrary library;
    library.openPaths({writeDisc(*m_dir, "a.iso", both), writeDisc(*m_dir, "b.iso")});
    QTRY_VERIFY(isRead(library));
    QCOMPARE(library.at(0).channelTypes, QList<int>{DSDPIPE_CHANNEL_MULTICHANNEL});
    QCOMPARE(library.at(1).channelTypes, QList<int>{DSDPIPE_CHANNEL_STEREO});
}

void TestDiscLibrary::convertsBothAreas()
{
    OutputSettings::setPreferredArea(OutputSettings::BOTH_AREAS);
    Disc both;
    both.multichannelTracks = 3;
    DiscLibrary library;
    library.openPaths({writeDisc(*m_dir, "a.iso", both), writeDisc(*m_dir, "b.iso")});
    QTRY_VERIFY(isRead(library));
    const int id = library.at(0).id;
    QCOMPARE(library.at(0).shownTracks().size(), 5);

    /* The first multichannel track */
    library.chooseTrack(id, 2, false);
    QList<DsdPipeParameters> tasks = library.at(0).tasks(m_settings);
    QCOMPARE(tasks.size(), 2);
    QCOMPARE(tasks.at(0).channelType, int(DSDPIPE_CHANNEL_STEREO));
    QCOMPARE(tasks.at(0).selectedTrackCount(), 2);
    QCOMPARE(tasks.at(1).channelType, int(DSDPIPE_CHANNEL_MULTICHANNEL));
    QCOMPARE(tasks.at(1).selectedTrackCount(), 2);
    QVERIFY(!tasks.at(1).isTrackSelected(1));
    QVERIFY(tasks.at(0).albumFolder);
    QVERIFY(tasks.at(0).albumFolder == tasks.at(1).albumFolder);
    QVERIFY(!library.at(1).tasks(m_settings).first().albumFolder);

    /* An area without tracks is not converted, and the other needs no folder of its own */
    library.chooseTrack(id, 0, false);
    library.chooseTrack(id, 1, false);
    tasks = library.at(0).tasks(m_settings);
    QCOMPARE(tasks.size(), 1);
    QCOMPARE(tasks.first().channelType, int(DSDPIPE_CHANNEL_MULTICHANNEL));
    QVERIFY(!tasks.first().albumFolder);
}

void TestDiscLibrary::searchesFolders()
{
    writeDisc(*m_dir, "music/Disc 10.iso");
    writeDisc(*m_dir, "music/Disc 2.iso");
    writeDisc(*m_dir, "music/more/Extra.ISO");
    writeGarbage(*m_dir, "music/notes.txt");
    QDir().mkdir(m_dir->filePath("empty"));

    DiscLibrary library;
    QSignalSpy opened(&library, &DiscLibrary::opened);
    library.openPaths({m_dir->filePath("music")});
    QTRY_VERIFY(isRead(library));
    QCOMPARE(library.count(), 3);
    QVERIFY(library.at(0).path().endsWith("Disc 2.iso"));
    QVERIFY(library.at(1).path().endsWith("Disc 10.iso"));

    library.openPaths({m_dir->filePath("empty")});
    QTRY_COMPARE(opened.count(), 2);
    QVERIFY(opened.last().first().value<QList<int>>().isEmpty());
}

void TestDiscLibrary::convertsNothingWithoutTracks()
{
    DiscLibrary library;
    library.openPaths({writeDisc(*m_dir, "a.iso")});
    QTRY_VERIFY(isRead(library));
    const int id = library.at(0).id;
    library.chooseAllTracks(id, false);
    QVERIFY(library.at(0).tasks(m_settings).isEmpty());
    library.chooseTrack(id, 1, true);
    QCOMPARE(library.at(0).tasks(m_settings).size(), 1);
    library.chooseAllTracks(id, true);
    QCOMPARE(library.at(0).tasks(m_settings).first().selectedTrackCount(), 2);
}

void TestDiscLibrary::hasCovers()
{
    const QByteArray cover = writeCover(*m_dir, "with");
    DiscLibrary library;
    library.openPaths({writeDisc(*m_dir, "with/a.iso"), writeDisc(*m_dir, "without/b.iso")});
    QTRY_VERIFY(isRead(library));
    QCOMPARE(library.at(0).cover(), cover);
    QVERIFY(!library.at(0).thumbnail.isNull());
    QVERIFY(library.at(1).cover().isEmpty());
    QVERIFY(library.at(1).thumbnail.isNull());
}

void TestDiscLibrary::joinsLooseFiles()
{
    Disc disc;
    disc.stereoTracks = 3;
    const QStringList files = writeTracks(*m_dir, "album", disc);

    DiscLibrary library;
    const QAbstractItemModelTester tester(&library);
    QSignalSpy merged(&library, &DiscLibrary::merged);
    library.openPaths({files.at(2), files.at(0)});
    QTRY_COMPARE(merged.count(), 1);
    QCOMPARE(library.count(), 1);
    QCOMPARE(merged.first().at(1).toInt(), library.at(0).id);
    library.openPaths({m_dir->filePath("album")});
    QTRY_COMPARE(merged.count(), 2);

    const Album &album = library.at(0);
    QCOMPARE(library.count(), 1);
    QCOMPARE(album.name(), QString("Test album"));
    const QList<Album::Track> tracks = album.shownTracks();
    QCOMPARE(tracks.size(), 3);
    QCOMPARE(album.area(DSDPIPE_CHANNEL_STEREO).tracks.size(), 3);
    for (int i = 0; i < 3; ++i) {
        QCOMPARE(tracks.at(i).info.title, QString("Track %1").arg(i + 1));
        QCOMPARE(album.sources.at(tracks.at(i).source).path, files.at(i));
    }

    /* Each file is converted on its own */
    library.chooseTrack(album.id, 1, false);
    const QList<DsdPipeParameters> tasks = album.tasks(m_settings);
    QCOMPARE(tasks.size(), 2);
    QCOMPARE(tasks.at(0).source, files.at(0));
    QCOMPARE(tasks.at(1).source, files.at(2));
}

void TestDiscLibrary::keepsOtherFilesApart()
{
    Disc other;
    other.title = "Other album";
    other.stereoTracks = 1;
    writeTracks(*m_dir, "mixed/one", other);
    writeTracks(*m_dir, "mixed/two", other);
    writeDsf(*m_dir, "mixed/x.dsf", 1.0);       /* These two have no title */
    writeDsf(*m_dir, "mixed/y.dsf", 1.0);

    DiscLibrary library;
    library.openPaths({m_dir->filePath("mixed")});
    QTRY_VERIFY(isRead(library));
    QCOMPARE(library.count(), 4);
    const Album &untitled = library.at(3);
    QCOMPARE(untitled.name(), QString("y.dsf"));
    QCOMPARE(untitled.titleOf(untitled.shownTracks().first()), QString("y"));
}

void TestDiscLibrary::followsCopy()
{
    HeldCopy held(*m_dir, "copy.iso");
    DiscLibrary library;
    const QString drive = writeDisc(*m_dir, "drive.iso");
    library.openPaths({drive, writeGarbage(*m_dir, "copy.iso")});
    QTRY_VERIFY(isRead(library));
    const int id = library.at(0).id;

    /* The file that is replaced is not open any more */
    library.useCopy(id, held.path, held.copy);
    QCOMPARE(library.count(), 1);
    DsdPipeParameters task = library.at(0).tasks(m_settings).first();
    QCOMPARE(task.source, held.path);
    QVERIFY(task.copy == held.copy);

    library.endCopy(id, false);
    task = library.at(0).tasks(m_settings).first();
    QCOMPARE(task.source, drive);
    QVERIFY(!task.copy);

    library.useCopy(id, held.path, held.copy);
    library.endCopy(id, true);
    task = library.at(0).tasks(m_settings).first();
    QCOMPARE(task.source, held.path);
    QVERIFY(!task.copy);
}

void TestDiscLibrary::closesWhileReading()
{
    QStringList paths;
    for (int i = 0; i < 20; ++i)
        paths << writeDisc(*m_dir, QString("%1.iso").arg(i));
    {
        DiscLibrary library;
        library.openPaths(paths);
    }
    {
        DiscLibrary library;
        library.openPaths(paths);
        QTRY_COMPARE(library.count(), paths.size());
        library.close({library.at(0).id, library.at(19).id});
    }
    QCoreApplication::processEvents(); /* nothing may arrive any more */
}

QTEST_MAIN(TestDiscLibrary)
#include "test_disclibrary.moc"
