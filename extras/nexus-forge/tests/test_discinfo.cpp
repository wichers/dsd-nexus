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
#include "pipeline/dsdworker.h"

#include <libdsdpipe/dsdpipe.h>

#include <QFile>
#include <QSignalSpy>
#include <QTest>

using namespace Fixtures;

class TestDiscInfo : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase() { useSettings(m_dir); }
    void readsBothAreas();
    void readsOnlyArea();
    void readsCoverAndPauses();
    void readsEditedTexts();
    void computesCompression();
    void readsConvertedFiles_data();
    void readsConvertedFiles();
    void explainsFailure();
    void predictsOutputSize();
    void countsSelectedTracks();

private:
    QTemporaryDir m_dir;

    static void convert(const DsdPipeParameters &param)
    {
        DsdWorker worker;
        QSignalSpy finished(&worker, &DsdWorker::finished);
        worker.run(param);
        QCOMPARE(finished.count(), 1);
        QCOMPARE(finished.first().at(0).toInt(), int(DSDPIPE_OK));
    }
};

void TestDiscInfo::readsBothAreas()
{
    Disc disc;
    disc.stereoTracks = 3;
    disc.multichannelTracks = 2;
    disc.framesPerTrack = 150;
    const QString path = writeDisc(m_dir, "both.iso", disc);

    QString error;
    const DiscInfo info = DiscInfo::read(path, &error);
    QVERIFY2(info.isValid(), qPrintable(error));
    QCOMPARE(info.title, QString("Test album"));
    QCOMPARE(info.artist, QString("Test artist"));
    QCOMPARE(info.catalogNumber, QString("TEST-0001"));
    QCOMPARE(info.size, quint64(QFileInfo(path).size()));
    QVERIFY(info.fileName.contains("Test album"));

    QCOMPARE(info.areas.size(), 2);
    const AreaInfo *stereo = info.area(DSDPIPE_CHANNEL_STEREO);
    const AreaInfo *multichannel = info.area(DSDPIPE_CHANNEL_MULTICHANNEL);
    QVERIFY(stereo && multichannel);
    QCOMPARE(stereo, &info.areas.first());
    QCOMPARE(stereo->channels, 2);
    QCOMPARE(stereo->tracks.size(), 3);
    QCOMPARE(stereo->rateName(), QString("DSD64"));
    QCOMPARE(stereo->dst, false);
    QCOMPARE(stereo->seconds(), 6.0);
    QCOMPARE(multichannel->channels, MULTICHANNEL_COUNT);
    QCOMPARE(multichannel->tracks.size(), 2);

    const TrackInfo &track = stereo->tracks.at(1);
    QCOMPARE(track.number, 2);
    QCOMPARE(track.title, QString("Track 2"));
    QCOMPARE(track.performer, QString("Test artist"));
    QCOMPARE(track.isrc, QString("NLTST2600002"));
    QCOMPARE(track.seconds, 2.0);
}

/** What is played has the pauses of the disc, as libdsdpipe reads them */
void TestDiscInfo::readsCoverAndPauses()
{
    Disc disc;
    disc.pauseFrames = 30;
    const QByteArray cover = writeCover(m_dir, "pauses");
    const QString path = writeDisc(m_dir, "pauses/a.iso", disc);
    QString error;
    const DiscInfo info = DiscInfo::read(path, &error);
    QCOMPARE(info.cover, cover);
    const QVector<TrackInfo> &tracks = info.areas.first().tracks;
    QCOMPARE(tracks.at(0).seconds, 1.0);
    QCOMPARE(tracks.at(0).playFrames, 105u);
    QCOMPARE(tracks.at(0).playSeconds, 1.4);
    QCOMPARE(tracks.at(1).playFrames, 75u);

    DsdPipeParameters param = task(m_dir, path, DSD_FORMAT_DSDIFF | DSD_FORMAT_EDIT_MASTER, "master");
    convert(param);
    const QStringList files = filesIn(param.outputDir, "dff");
    QCOMPARE(files.size(), 3);
    for (const QString &file : files) {
        const DiscInfo copy = DiscInfo::read(file, &error);
        QCOMPARE(copy.cover, cover);
        QCOMPARE(copy.areas.first().tracks.first().playFrames, 75u);
    }
}

void TestDiscInfo::readsOnlyArea()
{
    Disc disc;
    disc.artist.clear();
    QString error;
    DiscInfo info = DiscInfo::read(writeDisc(m_dir, "stereo.iso", disc), &error);
    QCOMPARE(info.areas.size(), 1);
    QVERIFY(info.area(DSDPIPE_CHANNEL_STEREO));
    QVERIFY(!info.area(DSDPIPE_CHANNEL_MULTICHANNEL));
    QVERIFY(info.artist.isEmpty());
    QVERIFY(info.copyright.isEmpty());

    disc.stereoTracks = 0;
    disc.multichannelTracks = 1;
    info = DiscInfo::read(writeDisc(m_dir, "multichannel.iso", disc), &error);
    QCOMPARE(info.areas.size(), 1);
    QVERIFY(info.area(DSDPIPE_CHANNEL_MULTICHANNEL));
}

/** An ID3v2.3 tag with texts of less than 100 characters */
static QByteArray id3Tag(const QList<QPair<QByteArray, QByteArray>> &texts)
{
    QByteArray frames;
    for (const auto &[id, text] : texts) {
        frames += id + QByteArray(3, '\0') + char(text.size() + 1) + QByteArray(3, '\0') + text;
    }
    return QByteArray("ID3\3\0\0\0\0", 8) + char(frames.size() >> 7) + char(frames.size() & 0x7f)
           + frames;
}

void TestDiscInfo::readsEditedTexts()
{
    Disc disc;
    disc.multichannelTracks = 2;
    const QString path = writeDisc(m_dir, "edited.iso", disc);

    QFile sidecar(path + ".xml");
    QVERIFY(sidecar.open(QIODevice::WriteOnly));
    sidecar.write("<SacdId3Overlay version=\"1\"><Area type=\"stereo\">");
    for (int i = 1; i <= 2; ++i) {
        const QByteArray number = QByteArray::number(i);
        sidecar.write("<Track number=\"" + number + "\"><Id3>"
                      + id3Tag({{"TIT2", "Edited " + number}, {"TPE1", "Edited artist"},
                                {"TALB", "Edited album"}}).toBase64()
                      + "</Id3></Track>");
    }
    sidecar.write("</Area></SacdId3Overlay>");
    sidecar.close();

    QString error;
    const DiscInfo info = DiscInfo::read(path, &error);
    QVERIFY2(info.isValid(), qPrintable(error));
    QCOMPARE(info.title, QString("Edited album"));
    QCOMPARE(info.catalogNumber, QString("TEST-0001"));

    const AreaInfo *stereo = info.area(DSDPIPE_CHANNEL_STEREO);
    const AreaInfo *multichannel = info.area(DSDPIPE_CHANNEL_MULTICHANNEL);
    QVERIFY(stereo && multichannel);
    QCOMPARE(stereo->tracks.at(1).title, QString("Edited 2"));
    QCOMPARE(stereo->tracks.at(1).performer, QString("Edited artist"));
    QCOMPARE(stereo->tracks.at(1).seconds, 1.0);
    QCOMPARE(multichannel->tracks.at(1).title, QString("Track 2"));
}

void TestDiscInfo::computesCompression()
{
    Disc disc;
    disc.dstFrameSize = 9408 / 4; /* a stereo frame of DSD64 has 9408 bytes */
    disc.framesPerTrack = 750;
    QString error;
    const DiscInfo info = DiscInfo::read(writeDisc(m_dir, "dst.iso", disc), &error);
    QVERIFY(info.isValid());
    const AreaInfo &area = info.areas.first();
    QVERIFY(area.dst);
    /* Sectors also have headers */
    QVERIFY2(area.compression > 3.5 && area.compression <= 4.0,
             qPrintable(QString::number(area.compression)));
}

void TestDiscInfo::readsConvertedFiles_data()
{
    QTest::addColumn<int>("format");
    QTest::addColumn<QString>("extension");
    QTest::addColumn<int>("sourceType");
    QTest::newRow("DSF") << int(DSD_FORMAT_DSF) << "dsf" << int(DSDPIPE_SOURCE_DSF);
    QTest::newRow("DSDIFF") << int(DSD_FORMAT_DSDIFF) << "dff" << int(DSDPIPE_SOURCE_DSDIFF);
}

void TestDiscInfo::readsConvertedFiles()
{
    QFETCH(int, format);
    QFETCH(QString, extension);
    QFETCH(int, sourceType);
    const DsdPipeParameters param = task(m_dir, writeDisc(m_dir, "source.iso"),
                                         static_cast<uint32_t>(format), extension);
    convert(param);
    const QStringList files = filesIn(param.outputDir, extension);
    QCOMPARE(files.size(), 2);

    QString error;
    const DiscInfo info = DiscInfo::read(files.at(1), &error);
    QVERIFY2(info.isValid(), qPrintable(error));
    QCOMPARE(info.sourceType, sourceType);
    QCOMPARE(info.areas.size(), 1);
    QCOMPARE(info.areas.first().channels, 2);
    QCOMPARE(info.areas.first().tracks.size(), 1);
    QCOMPARE(info.areas.first().tracks.first().title, QString("Track 2"));
    QCOMPARE(info.areas.first().seconds(), 1.0);
}

void TestDiscInfo::explainsFailure()
{
    for (const QString &path : {writeGarbage(m_dir, "bad.iso"), writeGarbage(m_dir, "bad.dsf"),
                                writeGarbage(m_dir, "bad.dff"), writeGarbage(m_dir, "bad.txt"),
                                m_dir.filePath("missing.iso")}) {
        QString error;
        QVERIFY(!DiscInfo::read(path, &error).isValid());
        QVERIFY2(!error.isEmpty(), qPrintable(path));
    }
}

void TestDiscInfo::predictsOutputSize()
{
    Disc disc;
    disc.framesPerTrack = 750;
    DsdPipeParameters param = task(m_dir, writeDisc(m_dir, "size.iso", disc),
                                   DSD_FORMAT_DSF | DSD_FORMAT_WAV, "size");
    param.pcmBitDepth = 24;
    convert(param);

    qint64 written = 0;
    for (const QString &file : filesIn(param.outputDir, "*"))
        written += QFileInfo(file).size();
    const DsdPipeParameters::OutputSize expected = param.outputSize();
    QVERIFY(!expected.upperBound);
    QVERIFY2(qAbs(double(written) / double(expected.bytes) - 1.0) < 0.01,
             qPrintable(QString("%1 expected, %2 written").arg(expected.bytes).arg(written)));

    param.outputFormats = DSD_FORMAT_FLAC;
    QVERIFY(param.outputSize().upperBound);

    param.outputFormats = DSD_FORMAT_DSF;
    const quint64 dsd = param.outputSize().bytes;
    param.outputFormats = DSD_FORMAT_WAVPACK;
    QVERIFY(param.outputSize().upperBound);
    QCOMPARE(param.outputSize().bytes, dsd);
    param.wavpackAudio = DSDPIPE_WAVPACK_FLOAT;
    param.pcmSampleRate = 44100;
    QCOMPARE(param.outputSize().bytes * 2, dsd); /* 32 bits are 1/64 of the rate of DSD64 */
}

void TestDiscInfo::countsSelectedTracks()
{
    Disc disc;
    disc.stereoTracks = 12;
    DsdPipeParameters param = task(m_dir, writeDisc(m_dir, "tracks.iso", disc), DSD_FORMAT_DSF);
    QCOMPARE(param.selectedTrackCount(), 12);
    QCOMPARE(param.selectedSeconds(), 12.0);
    param.trackSpec = "2,12";
    QCOMPARE(param.selectedTrackCount(), 2);
    QCOMPARE(param.selectedSeconds(), 2.0);
    QVERIFY(!param.isTrackSelected(1));
}

QTEST_GUILESS_MAIN(TestDiscInfo)
#include "test_discinfo.moc"
