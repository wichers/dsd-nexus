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
#include "pipeline/album.h"
#include "pipeline/albumfolder.h"
#include "pipeline/conversionqueue.h"
#include "pipeline/outputsettings.h"
#include "ui/outputoptionswidget.h"

#include <libdsdpipe/dsdpipe.h>

#include <QDir>
#include <QMimeData>
#include <QSignalSpy>
#include <QTest>

using namespace Fixtures;

class TestConversionQueue : public QObject
{
    Q_OBJECT
private slots:
    void init()
    {
        m_dir.reset(new QTemporaryDir);
        useSettings(*m_dir);
    }
    void convertsToAlbumFolder();
    void convertsBothAreasToOneAlbumFolder();
    void convertsTrackFilesToOneAlbumFolder();
    void keepsTrackFilesWithEqualNames();
    void continuesAfterFailure();
    void retriesOnlyFailedTasks();
    void convertsInListOrder();
    void protectsRunningTask();
    void stops();
    void removesTasks();
    void changesQueuedTasks();
    void tellsHowFarItIs();
    void keepsPauses();
    void movesPadding();
    void writesId3Version();
    void writesDiscLog();
    void convertsToPcmAsChosen();
    void writesReplayGain();
    void writesWavpack();
    void namesTracksAsChosen();
    void namesEditMasterAsChosen();
    void makesFoldersInFolders();
    void makesOneFolderPerDiscOfASet();
    void makesOneFolderPerAreaIfTheMaskHasIt();
    void failsWithAWrongMask();
    void namesDamagedTracks();
    void namesLoudTracks();
    void convertsWhileCopying();
    void failsWithTheCopy();
    void stopsWithoutTheCopy();

private:
    QList<qint64> sizesWithSavedOptions(DsdPipeParameters param);
    QScopedPointer<QTemporaryDir> m_dir;

    /** Its image is gone when the conversion starts */
    DsdPipeParameters missingTask(const QString &name, const QString &outputFolder)
    {
        const DsdPipeParameters param = task(*m_dir, writeDisc(*m_dir, name), DSD_FORMAT_DSF,
                                             outputFolder);
        QFile::remove(param.source);
        return param;
    }

    /** Tasks of an album that is made of these files */
    QList<DsdPipeParameters> tasksOfFiles(const QStringList &files, uint32_t formats)
    {
        Album album;
        album.state = Album::Ready;
        album.channelTypes = {DSDPIPE_CHANNEL_STEREO};
        for (const QString &file : files)
            album.sources << Album::Source{file, task(*m_dir, file, formats).disc, {}};
        return album.tasks(task(*m_dir, files.first(), formats));
    }

    static bool convertAll(ConversionQueue &queue)
    {
        QSignalSpy stopped(&queue, &ConversionQueue::stopped);
        queue.start();
        return stopped.count() == 1 || stopped.wait(60000);
    }

    static QByteArray contents(const QString &path)
    {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }

    /** Number of finished tasks with such tracks */
    static int countProblems(const ConversionQueue &queue, QList<int> AudioProblems::*tracks)
    {
        int count = 0;
        for (int row = 0; row < queue.count(); ++row)
            count += !(queue.at(row).problems.*tracks).isEmpty();
        return count;
    }
};

void TestConversionQueue::convertsToAlbumFolder()
{
    ConversionQueue queue;
    queue.add({task(*m_dir, writeDisc(*m_dir, "a.iso"), DSD_FORMAT_DSF)});
    QVERIFY(!queue.isBusy());
    QVERIFY(!queue.running());
    QVERIFY(convertAll(queue));

    const ConversionTask *done = &queue.at(0);
    QCOMPARE(done->status, ConversionTask::Finished);
    QVERIFY(done->outputPath.startsWith(done->param.outputDir + '/'));
    QCOMPARE(filesIn(done->outputPath, "dsf").size(), 2);
    QVERIFY(done->outputBytes > 0);
    QCOMPARE(done->stats.progress().totalPercent, 100.0);
}

void TestConversionQueue::convertsBothAreasToOneAlbumFolder()
{
    Disc disc;
    disc.stereoTracks = 1;
    disc.multichannelTracks = 1;
    disc.dstFrameSize = 1000;
    /* DST frames are copied as they are, because the disc has none that can be decoded */
    DsdPipeParameters stereo = task(*m_dir, writeDisc(*m_dir, "a.iso", disc), DSD_FORMAT_DSDIFF);
    stereo.writeDst = true;
    stereo.albumFolder = std::make_shared<AlbumFolder>(true, false);
    DsdPipeParameters multichannel = stereo;
    multichannel.channelType = DSDPIPE_CHANNEL_MULTICHANNEL;
    DsdPipeParameters elsewhere = multichannel;
    elsewhere.outputDir = m_dir->filePath("elsewhere");

    ConversionQueue queue;
    queue.add({stereo, multichannel, stereo, elsewhere});
    QVERIFY(convertAll(queue));

    const auto folder = [&queue](int row) {
        return queue.at(row).status == ConversionTask::Finished ? queue.at(row).outputPath : queue.at(row).error;
    };
    const QString album = QFileInfo(folder(0)).path();
    QVERIFY(album.startsWith(stereo.outputDir + '/'));
    QCOMPARE(folder(0), album + "/Stereo");
    QCOMPARE(folder(1), album + "/Multi-channel");
    /* Converted again, without touching the first files */
    QCOMPARE(folder(2), album + " (1)/Stereo");
    QVERIFY(folder(3).startsWith(elsewhere.outputDir + '/'));
    QVERIFY(folder(3).endsWith("/Multi-channel"));
}

/** Sizes of the DSF files after the options were saved as defaults, shown and used */
QList<qint64> TestConversionQueue::sizesWithSavedOptions(DsdPipeParameters param)
{
    OutputSettings::save(param);
    OutputOptionsWidget options;
    options.setParameters(OutputSettings::load());
    param.copyConfigurationFrom(options.parameters());

    ConversionQueue queue;
    queue.add({param});
    QList<qint64> sizes;
    if (convertAll(queue)) {
        const QStringList files = filesIn(param.outputDir, "dsf");
        for (const QString &file : files)
            sizes << QFileInfo(file).size();
    }
    return sizes;
}

void TestConversionQueue::keepsPauses()
{
    Disc disc;
    disc.pauseFrames = 30;
    const QString path = writeDisc(*m_dir, "a.iso", disc);
    const QList<qint64> plain = sizesWithSavedOptions(task(*m_dir, path, DSD_FORMAT_DSF, "plain"));
    DsdPipeParameters param = task(*m_dir, path, DSD_FORMAT_DSF, "paused");
    param.keepPauses = true;
    const QList<qint64> paused = sizesWithSavedOptions(param);

    QCOMPARE(plain.size(), 2);
    QCOMPARE(paused.size(), 2);
    QVERIFY(paused.at(0) > plain.at(0));
    QCOMPARE(paused.at(1), plain.at(1));
}

/** The block that was padded is missing from the first track */
void TestConversionQueue::movesPadding()
{
    const QString path = writeDisc(*m_dir, "a.iso");
    const QList<qint64> plain = sizesWithSavedOptions(task(*m_dir, path, DSD_FORMAT_DSF, "plain"));
    DsdPipeParameters param = task(*m_dir, path, DSD_FORMAT_DSF, "moved");
    param.dsfNoPadding = true;
    const QList<qint64> moved = sizesWithSavedOptions(param);

    QCOMPARE(plain.size(), 2);
    QCOMPARE(moved.size(), 2);
    QCOMPARE(plain.at(0) - moved.at(0), qint64(2 * 4096));
    QCOMPARE(moved.at(1), plain.at(1));
}

void TestConversionQueue::writesId3Version()
{
    const QString path = writeDisc(*m_dir, "a.iso");
    QCOMPARE(sizesWithSavedOptions(task(*m_dir, path, DSD_FORMAT_DSF, "v23")).size(), 2);
    DsdPipeParameters param = task(*m_dir, path, DSD_FORMAT_DSF, "v24");
    param.id3Version = 4;
    QCOMPARE(sizesWithSavedOptions(param).size(), 2);

    const auto count = [this](const QString &folder, const char *header) {
        return contents(filesIn(m_dir->filePath(folder), "dsf").first()).count(QByteArray(header, 4));
    };
    QCOMPARE(count("v24", "ID3\4"), 1);
    QCOMPARE(count("v23", "ID3\3"), 1);
}

void TestConversionQueue::writesDiscLog()
{
    const QString path = writeDisc(*m_dir, "a.iso");
    sizesWithSavedOptions(task(*m_dir, path, DSD_FORMAT_DSF, "without"));
    QCOMPARE(filesIn(m_dir->filePath("without"), "log").size(), 0);

    DsdPipeParameters param = task(*m_dir, path, DSD_FORMAT_DSF, "with");
    param.discLog = true;
    sizesWithSavedOptions(param);
    const QStringList logs = filesIn(m_dir->filePath("with"), "log");
    QCOMPARE(logs.size(), 1);
    QVERIFY(contents(logs.first()).contains("a.iso"));
    /* With the album, not next to its folder */
    QCOMPARE(QFileInfo(logs.first()).path(),
             QFileInfo(filesIn(m_dir->filePath("with"), "dsf").first()).path());
}

void TestConversionQueue::convertsToPcmAsChosen()
{
    const QString path = writeDisc(*m_dir, "a.iso");
    DsdPipeParameters param = task(*m_dir, path, DSD_FORMAT_WAV, "chosen");
    param.discLog = true;
    param.pcmSampleRate = 96000;
    param.pcmVolume = -4.5;
    param.pcmLfeVolume = 2.5;
    param.pcmFilter = m_dir->filePath("own.txt");
    QFile filter(param.pcmFilter);
    QVERIFY(filter.open(QIODevice::WriteOnly));
    QVERIFY(filter.write(QByteArray("0.0125\n").repeated(80)) > 0);
    filter.close();
    sizesWithSavedOptions(param);

    const QStringList logs = filesIn(m_dir->filePath("chosen"), "log");
    QCOMPARE(logs.size(), 1);
    QVERIFY(contents(logs.first()).contains("96000 Hz, volume -4.5 dB, LFE +2.5 dB, filter own.txt"));

    /* A mistake in the settings ends the task with the reason */
    QVERIFY(filter.remove());
    OutputSettings::save(param);
    ConversionQueue queue;
    queue.add({param});
    QVERIFY(convertAll(queue));
    QCOMPARE(queue.at(0).status, ConversionTask::Failed);
    QVERIFY(queue.at(0).error.contains("own.txt"));
}

void TestConversionQueue::writesReplayGain()
{
    const QString path = writeDisc(*m_dir, "a.iso");
    DsdPipeParameters param = task(*m_dir, path, DSD_FORMAT_FLAC, "plain");
    sizesWithSavedOptions(param);
    param.replayGain = true;
    param.outputDir = m_dir->filePath("with");
    sizesWithSavedOptions(param);

    const auto count = [this](const QString &folder) {
        return contents(filesIn(m_dir->filePath(folder), "flac").first())
            .count("REPLAYGAIN_ALBUM_GAIN=");
    };
    QCOMPARE(count("plain"), 0);
    QCOMPARE(count("with"), 1);
}

void TestConversionQueue::writesWavpack()
{
    const QString path = writeDisc(*m_dir, "a.iso");
    DsdPipeParameters param = task(*m_dir, path, DSD_FORMAT_WAVPACK | DSD_FORMAT_CUE, "dsd");
    param.discLog = true;
    sizesWithSavedOptions(param);
    param.wavpackAudio = DSDPIPE_WAVPACK_FLOAT;
    param.outputDir = m_dir->filePath("float");
    sizesWithSavedOptions(param);

    const auto logOf = [this](const QString &folder) {
        return contents(filesIn(m_dir->filePath(folder), "log").first());
    };
    for (const QString &folder : {QString("dsd"), QString("float")}) {
        const QStringList tracks = filesIn(m_dir->filePath(folder), "wv");
        QCOMPARE(tracks.size(), 2);
        QVERIFY(contents(filesIn(m_dir->filePath(folder), "cue").first())
                    .contains(QFileInfo(tracks.first()).fileName().toUtf8()));
    }
    QVERIFY(!logOf("dsd").contains("PCM:"));
    QVERIFY(logOf("float").contains("PCM:"));
}

void TestConversionQueue::namesTracksAsChosen()
{
    const QString path = writeDisc(*m_dir, "a.iso");
    DsdPipeParameters param = task(*m_dir, path, DSD_FORMAT_DSF | DSD_FORMAT_CUE);
    param.trackMask = "%title% [%track% of %totaltracks%, %area%]";
    sizesWithSavedOptions(param);

    const QString name = "Track 1 [01 of 2, Stereo].dsf";
    const QStringList tracks = filesIn(param.outputDir, "dsf");
    QCOMPARE(tracks.size(), 2);
    QCOMPARE(QFileInfo(tracks.first()).fileName(), name);
    const QStringList cues = filesIn(param.outputDir, "cue");
    QCOMPARE(cues.size(), 1);
    QVERIFY(contents(cues.first()).contains(name.toUtf8()));
}

void TestConversionQueue::namesEditMasterAsChosen()
{
    DsdPipeParameters param = task(*m_dir, writeDisc(*m_dir, "a.iso"),
                                   DSD_FORMAT_EDIT_MASTER | DSD_FORMAT_CUE | DSD_FORMAT_XML);
    param.discLog = true;
    param.editMasterMask = "%album% by %albumartist%";
    sizesWithSavedOptions(param);

    for (const char *extension : {"dff", "cue", "xml", "log"}) {
        const QStringList files = filesIn(param.outputDir, extension);
        QCOMPARE(files.size(), 1);
        QCOMPARE(QFileInfo(files.first()).completeBaseName(), QString("Test album by Test artist"));
    }
    QVERIFY(contents(filesIn(param.outputDir, "cue").first()).contains("Test album by Test artist.dff"));
}

/** Albums share the folder of their artist, and only their own gets a number */
void TestConversionQueue::makesFoldersInFolders()
{
    DsdPipeParameters param = task(*m_dir, writeDisc(*m_dir, "a.iso"), DSD_FORMAT_DSF);
    param.albumMask = "%albumartist%/%album%";
    ConversionQueue queue;
    queue.add({param, param});
    QVERIFY(convertAll(queue));
    QCOMPARE(queue.at(0).outputPath, param.outputDir + "/Test artist/Test album");
    QCOMPARE(queue.at(1).outputPath, param.outputDir + "/Test artist/Test album (1)");
}

void TestConversionQueue::makesOneFolderPerDiscOfASet()
{
    Disc second;
    second.number = 2;
    second.count = 3;
    DsdPipeParameters standard = task(*m_dir, writeDisc(*m_dir, "a.iso", second), DSD_FORMAT_DSF);
    DsdPipeParameters own = standard;
    own.albumMask = "%album%/Disc %disc%";
    ConversionQueue queue;
    queue.add({standard, own});
    QVERIFY(convertAll(queue));
    QCOMPARE(queue.at(0).outputPath, standard.outputDir + "/Test artist - Test album (disc 2-3)");
    QCOMPARE(queue.at(1).outputPath, standard.outputDir + "/Test album/Disc 2");
}

/** The mask decides, so there are no more folders for the areas in that of the album */
void TestConversionQueue::makesOneFolderPerAreaIfTheMaskHasIt()
{
    Disc disc;
    disc.multichannelTracks = 1;
    DsdPipeParameters stereo = task(*m_dir, writeDisc(*m_dir, "a.iso", disc), DSD_FORMAT_DSF);
    stereo.albumMask = "%album% [%area%]";
    stereo.albumFolder = std::make_shared<AlbumFolder>(true, false);
    DsdPipeParameters multichannel = stereo;
    multichannel.channelType = DSDPIPE_CHANNEL_MULTICHANNEL;
    ConversionQueue queue;
    queue.add({stereo, multichannel, multichannel});
    QVERIFY(convertAll(queue));
    QCOMPARE(queue.at(0).outputPath, stereo.outputDir + "/Test album [Stereo]");
    QCOMPARE(queue.at(1).outputPath, stereo.outputDir + "/Test album [Multi-channel]");
    QCOMPARE(queue.at(2).outputPath, stereo.outputDir + "/Test album [Multi-channel] (1)");
}

/** The settings can be changed outside the program */
void TestConversionQueue::failsWithAWrongMask()
{
    const DsdPipeParameters good = task(*m_dir, writeDisc(*m_dir, "a.iso"), DSD_FORMAT_DSF);
    ConversionQueue queue;
    for (QString DsdPipeParameters::*mask : {&DsdPipeParameters::albumMask, &DsdPipeParameters::trackMask,
                                             &DsdPipeParameters::editMasterMask}) {
        DsdPipeParameters param = good;
        param.*mask = "%nothing%";
        queue.add({param});
    }
    QVERIFY(convertAll(queue));
    QCOMPARE(queue.countOf(ConversionTask::Failed), 3);
    QVERIFY(!QFile::exists(good.outputDir));
}

/** The end of the image is missing, so the end of the last track is silent */
void TestConversionQueue::namesDamagedTracks()
{
    ConversionQueue queue;
    const DsdPipeParameters param = task(*m_dir, writeDisc(*m_dir, "a.iso"), DSD_FORMAT_DSF);
    queue.add({param, task(*m_dir, writeDisc(*m_dir, "b.iso"), DSD_FORMAT_DSF, "two")});
    QVERIFY(QFile::resize(param.source, QFileInfo(param.source).size() - 100 * 2048));
    QVERIFY(convertAll(queue));

    QCOMPARE(queue.countOf(ConversionTask::Finished), 2);
    QCOMPARE(queue.at(0).problems.damaged, QList<int>{2});
    QVERIFY(queue.at(0).hasProblems());
    QVERIFY(!queue.at(1).hasProblems());

    /* A repaired image gives a clean result */
    writeDisc(*m_dir, "a.iso");
    QSignalSpy stopped(&queue, &ConversionQueue::stopped);
    queue.retry({0});
    QVERIFY(stopped.count() == 1 || stopped.wait(60000));
    QCOMPARE(queue.countOf(ConversionTask::Finished), 2);
    QVERIFY(!queue.at(0).hasProblems());
}

void TestConversionQueue::namesLoudTracks()
{
    Disc loud;
    loud.loud = true;
    const QString path = writeDisc(*m_dir, "loud.iso", loud);
    const auto pcmTask = [&](uint32_t format, int bitDepth, double volume, const QString &folder) {
        DsdPipeParameters param = task(*m_dir, path, format, folder);
        param.pcmBitDepth = bitDepth;
        param.pcmVolume = volume;
        return param;
    };
    ConversionQueue queue;
    queue.add({pcmTask(DSD_FORMAT_FLAC, 24, 6.0, "flac"),
               pcmTask(DSD_FORMAT_WAV, 32, 6.0, "float"),
               pcmTask(DSD_FORMAT_DSF, 24, 6.0, "dsf")});
    QVERIFY(convertAll(queue));

    /* Only the first one cannot hold what is above full scale */
    QCOMPARE(queue.countOf(ConversionTask::Finished), 3);
    QCOMPARE(countProblems(queue, &AudioProblems::loud), 1);
    QCOMPARE(countProblems(queue, &AudioProblems::damaged), 0);
    const AudioProblems problems = queue.at(0).problems;
    QCOMPARE(problems.loud, (QList<int>{1, 2}));

    /* The advice is enough, and not much more than that */
    queue.clear();
    queue.add({pcmTask(DSD_FORMAT_FLAC, 24, 6.0 - problems.excessDb, "lower"),
               pcmTask(DSD_FORMAT_FLAC, 24, 6.2 - problems.excessDb, "higher")});
    QVERIFY(convertAll(queue));
    QCOMPARE(countProblems(queue, &AudioProblems::loud), 1);
    QVERIFY(queue.at(0).problems.loud.isEmpty());
}

void TestConversionQueue::convertsWhileCopying()
{
    HeldCopy held(*m_dir, "copy.iso");
    ConversionQueue queue;
    queue.add({held.task(*m_dir, DSD_FORMAT_DSF)});
    QSignalSpy stopped(&queue, &ConversionQueue::stopped);
    queue.start();
    QTRY_VERIFY(queue.at(0).stats.progress().totalPercent > 0.0);
    QVERIFY(!QFile::exists(held.path));

    held.open();
    QVERIFY(stopped.count() == 1 || stopped.wait(60000));
    QCOMPARE(queue.countOf(ConversionTask::Finished), 1);
    QCOMPARE(held.copy->wait(60000), SACD_COPY_COMPLETE);
    const QStringList files = filesIn(queue.at(0).outputPath, "dsf");
    QCOMPARE(files.size(), 2);

    /* As from the finished image, and as when it is converted again */
    ConversionQueue other;
    other.add({task(*m_dir, held.path, DSD_FORMAT_DSF, "other")});
    QVERIFY(convertAll(other));
    stopped.clear();
    queue.retry({0});
    QVERIFY(stopped.count() == 1 || stopped.wait(60000));
    QCOMPARE(queue.countOf(ConversionTask::Finished), 1);
    const QStringList again = filesIn(queue.at(0).outputPath, "dsf");
    const QStringList expected = filesIn(m_dir->filePath("other"), "dsf");
    QCOMPARE(again.size(), 2);
    QCOMPARE(expected.size(), 2);
    for (int i = 0; i < 2; ++i) {
        QVERIFY(contents(files.at(i)) == contents(expected.at(i)));
        QVERIFY(contents(again.at(i)) == contents(expected.at(i)));
    }
    queue.clear();
}

void TestConversionQueue::failsWithTheCopy()
{
    HeldCopy held(*m_dir, "copy.iso");
    ConversionQueue queue;
    queue.add({held.task(*m_dir, DSD_FORMAT_DSF),
               task(*m_dir, writeDisc(*m_dir, "a.iso"), DSD_FORMAT_DSF, "two")});
    QSignalSpy stopped(&queue, &ConversionQueue::stopped);
    queue.start();
    QTRY_VERIFY(queue.at(0).stats.progress().totalPercent > 0.0);
    held.fail();
    QVERIFY(stopped.count() == 1 || stopped.wait(60000));
    QCOMPARE(queue.countOf(ConversionTask::Failed), 1);
    QCOMPARE(queue.countOf(ConversionTask::Finished), 1);
    QCOMPARE(queue.at(0).error, held.copy->failure());
    QVERIFY(!held.copy->failure().isEmpty());

    /* An older image with this name is not taken for the copy */
    writeDisc(*m_dir, "copy.iso");
    queue.retryFailed();
    QTRY_VERIFY(!queue.isBusy());
    QCOMPARE(queue.countOf(ConversionTask::Failed), 1);
    queue.clear();
}

void TestConversionQueue::stopsWithoutTheCopy()
{
    HeldCopy held(*m_dir, "copy.iso");
    ConversionQueue queue;
    queue.add({held.task(*m_dir, DSD_FORMAT_DSF)});
    QSignalSpy stopped(&queue, &ConversionQueue::stopped);
    queue.start();
    QTRY_VERIFY(queue.at(0).stats.progress().totalPercent > 0.0);
    queue.stop();
    QVERIFY(stopped.count() == 1 || stopped.wait(60000));
    QCOMPARE(queue.countOf(ConversionTask::Queued), 1);
    QCOMPARE(held.copy->wait(0), SACD_COPY_RUNNING);

    held.open();
    QCOMPARE(held.copy->wait(60000), SACD_COPY_COMPLETE);
    QVERIFY(convertAll(queue));
    QCOMPARE(queue.countOf(ConversionTask::Finished), 1);
    queue.clear();
}

void TestConversionQueue::convertsTrackFilesToOneAlbumFolder()
{
    Disc disc;
    disc.stereoTracks = 3;
    const QStringList files = writeTracks(*m_dir, "files", disc);
    ConversionQueue queue;
    queue.add(tasksOfFiles(files, DSD_FORMAT_DSF | DSD_FORMAT_CUE));
    QCOMPARE(queue.count(), 3);
    const auto hide = [&](bool isHidden) {
        const QString hidden = files.at(1) + ".hidden";
        return isHidden ? QFile::rename(files.at(1), hidden) : QFile::rename(hidden, files.at(1));
    };
    const auto names = [](const QStringList &paths) {
        QStringList result;
        for (const QString &path : paths)
            result << QFileInfo(path).fileName();
        return result;
    };
    QVERIFY(hide(true));
    QVERIFY(convertAll(queue));
    QCOMPARE(queue.countOf(ConversionTask::Failed), 1);

    /* The file that failed joins the others, with the number of its tag */
    QVERIFY(hide(false));
    QSignalSpy stopped(&queue, &ConversionQueue::stopped);
    queue.retryFailed();
    QVERIFY(stopped.count() == 1 || stopped.wait(60000));
    QCOMPARE(queue.countOf(ConversionTask::Finished), 3);
    const QString folder = queue.at(0).outputPath;
    QCOMPARE(queue.at(1).outputPath, folder);
    QCOMPARE(queue.at(2).outputPath, folder);
    QCOMPARE(names(filesIn(folder, "dsf")), names(files));
    QCOMPARE(filesIn(folder, "cue").size(), 3);

    /* Converted again, they get a folder together */
    stopped.clear();
    queue.retry({0, 1, 2});
    QVERIFY(stopped.count() == 1 || stopped.wait(60000));
    QCOMPARE(queue.countOf(ConversionTask::Finished), 3);
    QCOMPARE(queue.at(0).outputPath, folder + " (1)");
    QCOMPARE(queue.at(2).outputPath, folder + " (1)");
    QCOMPARE(filesIn(folder + " (1)", "dsf").size(), 3);
    QCOMPARE(filesIn(folder, "dsf").size(), 3);
}

/** Such files have the same number and title in their tags */
void TestConversionQueue::keepsTrackFilesWithEqualNames()
{
    Disc disc;
    disc.stereoTracks = 1;
    const QString file = writeTracks(*m_dir, "files", disc).first();
    const QString other = m_dir->filePath("files/other.dsf");
    QVERIFY(QFile::copy(file, other));

    ConversionQueue queue;
    queue.add(tasksOfFiles({file, other}, DSD_FORMAT_DSF));
    QVERIFY(convertAll(queue));
    QCOMPARE(queue.countOf(ConversionTask::Finished), 2);
    QCOMPARE(filesIn(m_dir->filePath("out"), "dsf").size(), 2);
}

void TestConversionQueue::continuesAfterFailure()
{
    ConversionQueue queue;
    queue.add({missingTask("gone.iso", "one"),
               task(*m_dir, writeDisc(*m_dir, "a.iso"), DSD_FORMAT_DSF, "two")});
    QSignalSpy started(&queue, &ConversionQueue::started);
    QSignalSpy stopped(&queue, &ConversionQueue::stopped);
    queue.start();
    QVERIFY(stopped.wait(60000));
    QCOMPARE(started.count(), 1);
    QCOMPARE(stopped.first().at(0).toBool(), false);
    QVERIFY(!queue.isBusy());
    QCOMPARE(queue.countOf(ConversionTask::Failed), 1);
    QCOMPARE(queue.countOf(ConversionTask::Finished), 1);

    QCOMPARE(queue.at(0).status, ConversionTask::Failed);
    QVERIFY(!queue.at(0).error.isEmpty());
}

void TestConversionQueue::retriesOnlyFailedTasks()
{
    ConversionQueue queue;
    const DsdPipeParameters good = task(*m_dir, writeDisc(*m_dir, "a.iso"), DSD_FORMAT_DSF, "two");
    queue.add({missingTask("gone.iso", "one"), good});
    QVERIFY(convertAll(queue));

    writeDisc(*m_dir, "gone.iso");
    QSignalSpy stopped(&queue, &ConversionQueue::stopped);
    queue.retryFailed();
    QVERIFY(stopped.wait(60000));
    QCOMPARE(queue.countOf(ConversionTask::Finished), 2);
    /* A second conversion would have a folder of its own */
    QCOMPARE(QDir(good.outputDir).entryList(QDir::Dirs | QDir::NoDotAndDotDot).size(), 1);
}

void TestConversionQueue::convertsInListOrder()
{
    ConversionQueue queue;
    for (const char *name : {"a", "b", "c", "d"})
        queue.add({task(*m_dir, writeDisc(*m_dir, QString(name) + ".iso"), DSD_FORMAT_DSF, name)});
    const auto order = [&queue] {
        QString names;
        for (int row = 0; row < queue.count(); ++row)
            names += QFileInfo(queue.at(row).param.source).baseName();
        return names;
    };
    /* As a view does when rows are dragged before another one */
    const auto drag = [&queue](const QList<int> &rows, int before) {
        QModelIndexList indexes;
        for (const int row : rows) {
            for (int column = 0; column < queue.columnCount(); ++column)
                indexes << queue.index(row, column);
        }
        const std::unique_ptr<QMimeData> data(queue.mimeData(indexes));
        queue.dropMimeData(data.get(), Qt::MoveAction, before, 0, QModelIndex());
    };
    drag({3}, 0);
    QCOMPARE(order(), "dabc");
    drag({0, 2}, 4);
    QCOMPARE(order(), "acdb");
    drag({1, 3}, 1);
    QCOMPARE(order(), "acbd");
    drag({0}, -1);      /* Behind the last one */
    QCOMPARE(order(), "cbda");

    queue.start();
    QVERIFY(queue.running());
    QVERIFY(queue.running()->param.source.endsWith("c.iso"));
}

void TestConversionQueue::protectsRunningTask()
{
    ConversionQueue queue;
    queue.add({task(*m_dir, writeDisc(*m_dir, "a.iso"), DSD_FORMAT_DSF, "one"),
               task(*m_dir, writeDisc(*m_dir, "b.iso"), DSD_FORMAT_DSF, "two")});
    queue.start(); /* the end is reported by the event loop, which does not run yet */
    QVERIFY(queue.at(0).isActive());
    queue.remove({0});
    QCOMPARE(queue.count(), 2);
    queue.retry({0});
    QVERIFY(queue.at(0).isActive());

    queue.clear();
    QCOMPARE(queue.count(), 1);
    QVERIFY(queue.at(0).isActive());
}

void TestConversionQueue::stops()
{
    ConversionQueue queue;
    queue.add({task(*m_dir, writeDisc(*m_dir, "a.iso"), DSD_FORMAT_DSF, "one"),
               task(*m_dir, writeDisc(*m_dir, "b.iso"), DSD_FORMAT_DSF, "two")});
    QSignalSpy stopped(&queue, &ConversionQueue::stopped);
    queue.start();
    queue.stop();
    QCOMPARE(queue.at(0).status, ConversionTask::Stopping);
    QVERIFY(stopped.wait(60000));
    QCOMPARE(stopped.first().at(0).toBool(), true);
    QVERIFY(!queue.isBusy());
    QVERIFY(queue.countOf(ConversionTask::Queued) >= 1);
    QCOMPARE(queue.countOf(ConversionTask::Failed), 0);

    QVERIFY(convertAll(queue));
    QCOMPARE(queue.countOf(ConversionTask::Finished), 2);
}

void TestConversionQueue::removesTasks()
{
    ConversionQueue queue;
    const DsdPipeParameters param = task(*m_dir, writeDisc(*m_dir, "a.iso"), DSD_FORMAT_DSF);
    queue.add({param, missingTask("gone.iso", "one")});
    QVERIFY(convertAll(queue));
    queue.add({param});

    queue.removeFinished();
    QCOMPARE(queue.count(), 2);
    QCOMPARE(queue.countOf(ConversionTask::Finished), 0);
    queue.remove({0});
    QCOMPARE(queue.count(), 1);
    QCOMPARE(queue.countOf(ConversionTask::Queued), 1);
}

void TestConversionQueue::changesQueuedTasks()
{
    ConversionQueue queue;
    Disc disc;
    disc.stereoTracks = 3;
    const DsdPipeParameters param = task(*m_dir, writeDisc(*m_dir, "a.iso", disc), DSD_FORMAT_DSF, "one");
    queue.add({param, param});
    queue.setTrackChosen(0, 2, false);
    QCOMPARE(queue.at(0).param.selectedTrackCount(), 2);
    QVERIFY(!queue.at(0).param.isTrackSelected(2));
    queue.setTrackChosen(0, 1, false);
    queue.setTrackChosen(0, 3, false);
    QCOMPARE(queue.at(0).param.selectedTrackCount(), 1);      /* A task without tracks has no use */
    QVERIFY(queue.at(0).param.isTrackSelected(3));

    DsdPipeParameters settings;
    settings.outputFormats = DSD_FORMAT_WAV;
    settings.outputDir = m_dir->filePath("two");
    queue.setSettings({0}, settings);
    QCOMPARE(queue.at(0).param.outputFormats, uint32_t(DSD_FORMAT_WAV));
    QCOMPARE(queue.at(0).param.selectedTrackCount(), 1);
    QCOMPARE(queue.at(0).param.source, param.source);
    QCOMPARE(queue.at(1).param.outputFormats, uint32_t(DSD_FORMAT_DSF));
    queue.setOutputFolder({1}, m_dir->filePath("three"));

    QVERIFY(convertAll(queue));
    QCOMPARE(filesIn(m_dir->filePath("two"), "wav").size(), 1);
    QCOMPARE(filesIn(m_dir->filePath("three"), "dsf").size(), 3);
    QCOMPARE(filesIn(m_dir->filePath("one"), "dsf").size(), 0);
}

void TestConversionQueue::tellsHowFarItIs()
{
    ConversionQueue queue;
    const DsdPipeParameters param = task(*m_dir, writeDisc(*m_dir, "a.iso"), DSD_FORMAT_DSF);
    queue.add({param, missingTask("gone.iso", "two")});
    QVERIFY(convertAll(queue));
    QCOMPARE(queue.endedCount(), 2);

    /* What ended before the last start does not count */
    queue.add({param, param});
    QVERIFY(queue.isPending(param));
    DsdPipeParameters other = param;
    other.channelType = DSDPIPE_CHANNEL_MULTICHANNEL;
    QVERIFY(!queue.isPending(other));
    /* A drive can have another disc since */
    Disc disc;
    disc.stereoTracks = 3;
    other = param;
    other.disc = task(*m_dir, writeDisc(*m_dir, "other.iso", disc), DSD_FORMAT_DSF).disc;
    QVERIFY(!queue.isPending(other));
    queue.start();
    QCOMPARE(queue.progress().position, 1);
    QCOMPARE(queue.progress().total, 2);
    QSignalSpy stopped(&queue, &ConversionQueue::stopped);
    QVERIFY(stopped.wait(60000));
    QCOMPARE(queue.progress().percent, 100.0);
    QVERIFY(!queue.isPending(param));
    QCOMPARE(queue.countOf(ConversionTask::Finished), 3);
}

QTEST_MAIN(TestConversionQueue)
#include "test_conversionqueue.moc"
