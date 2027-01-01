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

#include <QtTest>

#include "fixtures.h"
#include "player/album.h"

class TestAlbum : public QObject
{
    Q_OBJECT

private slots:
    void discWithBothAreas();
    void discWithOneArea();
    void fileWithoutTags();
    void unreadableFiles();
};

void TestAlbum::discWithBothAreas()
{
    QTemporaryDir dir;
    Fixtures::Disc disc;
    disc.multichannelTracks = 1;
    QString error;
    const Album album = Album::read(Fixtures::writeDisc(dir, "disc.iso", disc), &error);

    QVERIFY2(album.isValid(), qPrintable(error));
    QVERIFY(error.isEmpty());
    QCOMPARE(album.title, QString("Test album"));
    QCOMPARE(album.artist, QString("Test artist"));
    QCOMPARE(album.areas.size(), 2);

    const Area &stereo = album.area(DSDPIPE_CHANNEL_STEREO);
    QCOMPARE(stereo.channels, 2);
    QCOMPARE(stereo.tracks.size(), 2);
    QCOMPARE(stereo.tracks.at(1).position, 2);
    QCOMPARE(stereo.tracks.at(1).title, QString("Track 2"));
    QCOMPARE(stereo.tracks.at(1).seconds, 1.0);
    QCOMPARE(stereo.tracks.at(1).frames, 75u);

    const Area &multichannel = album.area(DSDPIPE_CHANNEL_MULTICHANNEL);
    QCOMPARE(multichannel.channels, Fixtures::MULTICHANNEL_COUNT);
    QCOMPARE(multichannel.tracks.size(), 1);
    QVERIFY(multichannel.dst);
}

void TestAlbum::discWithOneArea()
{
    QTemporaryDir dir;
    Fixtures::Disc disc;
    disc.stereoTracks = 0;
    disc.multichannelTracks = 3;
    QString error;
    const Album album = Album::read(Fixtures::writeDisc(dir, "disc.iso", disc), &error);

    QVERIFY2(album.isValid(), qPrintable(error));
    QVERIFY(!album.hasArea(DSDPIPE_CHANNEL_STEREO));
    /* The area that is there takes the place of the missing one */
    QCOMPARE(album.area(DSDPIPE_CHANNEL_STEREO).tracks.size(), 3);
}

void TestAlbum::fileWithoutTags()
{
    QTemporaryDir dir;
    QString error;
    const Album album = Album::read(Fixtures::writeDsf(dir, "Paper Boats.dsf", 1.0), &error);

    QVERIFY2(album.isValid(), qPrintable(error));
    QCOMPARE(album.sourceType, DSDPIPE_SOURCE_DSF);
    QCOMPARE(album.title, QString("Paper Boats"));
    QCOMPARE(album.areas.first().tracks.first().title, QString("Paper Boats"));
}

void TestAlbum::unreadableFiles()
{
    QTemporaryDir dir;
    for (const QString &path : {Fixtures::writeGarbage(dir, "garbage.iso"),
                                Fixtures::writeGarbage(dir, "garbage.dsf"),
                                Fixtures::writeGarbage(dir, "garbage.dff"),
                                Fixtures::writeGarbage(dir, "song.mp3"),
                                dir.filePath("missing.dsf")}) {
        QString error;
        QVERIFY(!Album::read(path, &error).isValid());
        QVERIFY2(!error.isEmpty(), qPrintable(path));
    }
}

QTEST_GUILESS_MAIN(TestAlbum)
#include "test_album.moc"
