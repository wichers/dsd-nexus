/*
 * DSD Nexus - Qt6 frontend for DSD audio conversion
 * Copyright (c) 2026 Alexander Wichers
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "fixtures.h"
#include "ui/convertlist.h"
#include "ui/detailspanel.h"
#include "ui/outputoptionswidget.h"

#include <libdsdpipe/dsdpipe.h>

#include <QDir>
#include <QLabel>
#include <QSignalSpy>
#include <QTest>
#include <QTreeWidget>

using namespace Fixtures;

class TestConvertList : public QObject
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
    void continuesAfterFailure();
    void retriesOnlyFailedTasks();
    void convertsInListOrder();
    void protectsRunningTask();
    void stops();
    void removesTasks();
    void showsEveryState();
    void keepsPauses();
    void movesPadding();
    void writesId3Version();
    void writesDiscLog();
    void convertsToPcmAsChosen();
    void writesReplayGain();
    void namesTracksAsChosen();
    void showsDamagedTracks();
    void showsLoudTracks();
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

    static bool convertAll(ConvertList &list)
    {
        QSignalSpy stopped(&list, &ConvertList::stopped);
        list.start();
        return stopped.count() == 1 || stopped.wait(60000);
    }

    static QByteArray contents(const QString &path)
    {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }

    static void select(ConvertList &list, int row)
    {
        auto *tree = list.findChild<QTreeWidget *>();
        tree->clearSelection();
        tree->topLevelItem(row)->setSelected(true);
    }
};

void TestConvertList::convertsToAlbumFolder()
{
    ConvertList list;
    list.addTasks({task(*m_dir, writeDisc(*m_dir, "a.iso"), DSD_FORMAT_DSF)});
    QVERIFY(!list.isBusy());
    QVERIFY(!list.currentTask());
    QVERIFY(convertAll(list));

    select(list, 0);
    const ConversionTask *done = list.currentTask();
    QCOMPARE(done->status, ConversionTask::Finished);
    QVERIFY(done->outputPath.startsWith(done->param.outputDir + '/'));
    QCOMPARE(filesIn(done->outputPath, "dsf").size(), 2);
    QVERIFY(done->outputBytes > 0);
    QCOMPARE(done->stats.progress().totalPercent, 100.0);
}

void TestConvertList::convertsBothAreasToOneAlbumFolder()
{
    Disc disc;
    disc.stereoTracks = 1;
    disc.multichannelTracks = 1;
    disc.dstFrameSize = 1000;
    /* DST frames are copied as they are, because the disc has none that can be decoded */
    DsdPipeParameters stereo = task(*m_dir, writeDisc(*m_dir, "a.iso", disc), DSD_FORMAT_DSDIFF);
    stereo.writeDst = true;
    stereo.albumFolder = std::make_shared<AlbumFolder>();
    DsdPipeParameters multichannel = stereo;
    multichannel.channelType = DSDPIPE_CHANNEL_MULTICHANNEL;
    DsdPipeParameters elsewhere = multichannel;
    elsewhere.outputDir = m_dir->filePath("elsewhere");

    ConvertList list;
    list.addTasks({stereo, multichannel, stereo, elsewhere});
    QVERIFY(convertAll(list));

    const auto folder = [&list](int row) {
        select(list, row);
        if (list.currentTask()->status != ConversionTask::Finished)
            return list.currentTask()->error;
        return list.currentTask()->outputPath;
    };
    const QString album = QFileInfo(folder(0)).path();
    QVERIFY(album.startsWith(stereo.outputDir + '/'));
    QCOMPARE(folder(0), album + "/Stereo");
    QCOMPARE(folder(1), album + "/Multi-channel");
    /* Converted again, without touching the first files */
    QCOMPARE(folder(2), album + "/Stereo (1)");
    QVERIFY(folder(3).startsWith(elsewhere.outputDir + '/'));
    QVERIFY(folder(3).endsWith("/Multi-channel"));
}

/** Sizes of the DSF files after the options were saved as defaults, shown and used */
QList<qint64> TestConvertList::sizesWithSavedOptions(DsdPipeParameters param)
{
    OutputOptionsWidget::saveDefaults(param);
    OutputOptionsWidget options;
    options.setParameters(OutputOptionsWidget::defaults());
    param.copyConfigurationFrom(options.parameters());

    ConvertList list;
    list.addTasks({param});
    QList<qint64> sizes;
    if (convertAll(list)) {
        const QStringList files = filesIn(param.outputDir, "dsf");
        for (const QString &file : files)
            sizes << QFileInfo(file).size();
    }
    return sizes;
}

void TestConvertList::keepsPauses()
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
void TestConvertList::movesPadding()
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

void TestConvertList::writesId3Version()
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

void TestConvertList::writesDiscLog()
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

void TestConvertList::convertsToPcmAsChosen()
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
    OutputOptionsWidget::saveDefaults(param);
    ConvertList list;
    list.addTasks({param});
    QVERIFY(convertAll(list));
    select(list, 0);
    QCOMPARE(list.currentTask()->status, ConversionTask::Failed);
    QVERIFY(list.currentTask()->error.contains("own.txt"));
}

void TestConvertList::writesReplayGain()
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

void TestConvertList::namesTracksAsChosen()
{
    const QString path = writeDisc(*m_dir, "a.iso");
    const QStringList names{"01.dsf", "01 - Track 1.dsf", "01 - Test artist - Track 1.dsf"};
    for (int format = 0; format < names.size(); format++) {
        const QString folder = QString::number(format);
        DsdPipeParameters param = task(*m_dir, path, DSD_FORMAT_DSF | DSD_FORMAT_CUE, folder);
        param.trackFormat = format;
        sizesWithSavedOptions(param);

        const QStringList tracks = filesIn(m_dir->filePath(folder), "dsf");
        QCOMPARE(tracks.size(), 2);
        QCOMPARE(QFileInfo(tracks.first()).fileName(), names.at(format));
        const QStringList cues = filesIn(m_dir->filePath(folder), "cue");
        QCOMPARE(cues.size(), 1);
        QVERIFY(contents(cues.first()).contains(names.at(format).toUtf8()));
    }
}

/** The end of the image is missing, so the end of the last track is silent */
void TestConvertList::showsDamagedTracks()
{
    ConvertList list;
    DetailsPanel panel;
    const DsdPipeParameters param = task(*m_dir, writeDisc(*m_dir, "a.iso"), DSD_FORMAT_DSF);
    list.addTasks({param, task(*m_dir, writeDisc(*m_dir, "b.iso"), DSD_FORMAT_DSF, "two")});
    QVERIFY(QFile::resize(param.source, QFileInfo(param.source).size() - 100 * 2048));
    QVERIFY(convertAll(list));

    QCOMPARE(list.countWithStatus(ConversionTask::Finished), 2);
    QCOMPARE(list.damagedCount(), 1);
    select(list, 0);
    QCOMPARE(list.currentTask()->problems.damaged, QList<int>{2});
    const auto shownResult = [&]() {
        panel.showTask(list.currentTask());
        QStringList texts;
        const QList<QLabel *> labels = panel.findChildren<QLabel *>();
        for (const QLabel *label : labels)
            texts << label->text();
        return texts.join('\n');
    };
    QVERIFY(shownResult().contains("silent spots"));
    select(list, 1);
    QVERIFY(!shownResult().contains("silent spots"));

    /* A repaired image gives a clean result */
    writeDisc(*m_dir, "a.iso");
    select(list, 0);
    QSignalSpy stopped(&list, &ConvertList::stopped);
    list.retrySelectedItems();
    QVERIFY(stopped.count() == 1 || stopped.wait(60000));
    QCOMPARE(list.countWithStatus(ConversionTask::Finished), 2);
    QCOMPARE(list.damagedCount(), 0);
}

void TestConvertList::showsLoudTracks()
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
    ConvertList list;
    list.addTasks({pcmTask(DSD_FORMAT_FLAC, 24, 6.0, "flac"),
                   pcmTask(DSD_FORMAT_WAV, 32, 6.0, "float"),
                   pcmTask(DSD_FORMAT_DSF, 24, 6.0, "dsf")});
    QVERIFY(convertAll(list));

    /* Only the first one cannot hold what is above full scale */
    QCOMPARE(list.countWithStatus(ConversionTask::Finished), 3);
    QCOMPARE(list.loudCount(), 1);
    QCOMPARE(list.damagedCount(), 0);
    select(list, 0);
    const AudioProblems problems = list.currentTask()->problems;
    QCOMPARE(problems.loud, (QList<int>{1, 2}));

    /* The advice is enough, and not much more than that */
    list.clear();
    list.addTasks({pcmTask(DSD_FORMAT_FLAC, 24, 6.0 - problems.excessDb, "lower"),
                   pcmTask(DSD_FORMAT_FLAC, 24, 6.2 - problems.excessDb, "higher")});
    QVERIFY(convertAll(list));
    QCOMPARE(list.loudCount(), 1);
    select(list, 0);
    QVERIFY(list.currentTask()->problems.loud.isEmpty());
}

void TestConvertList::convertsWhileCopying()
{
    HeldCopy held(*m_dir, "copy.iso");
    DetailsPanel panel;
    ConvertList list;
    connect(&list, &ConvertList::tasksChanged, &panel,
            [&]() { panel.showTask(list.currentTask()); });
    list.addTasks({held.task(*m_dir, DSD_FORMAT_DSF)});
    QSignalSpy stopped(&list, &ConvertList::stopped);
    list.start();
    QTRY_VERIFY(list.currentTask()->stats.progress().totalPercent > 0.0);
    QVERIFY(!QFile::exists(held.path));

    held.open();
    QVERIFY(stopped.count() == 1 || stopped.wait(60000));
    QCOMPARE(list.countWithStatus(ConversionTask::Finished), 1);
    QCOMPARE(held.copy->wait(60000), SACD_COPY_COMPLETE);
    select(list, 0);
    const QStringList files = filesIn(list.currentTask()->outputPath, "dsf");
    QCOMPARE(files.size(), 2);

    /* As from the finished image, and as when it is converted again */
    ConvertList other;
    other.addTasks({task(*m_dir, held.path, DSD_FORMAT_DSF, "other")});
    QVERIFY(convertAll(other));
    stopped.clear();
    list.retrySelectedItems();
    QVERIFY(stopped.count() == 1 || stopped.wait(60000));
    QCOMPARE(list.countWithStatus(ConversionTask::Finished), 1);
    const QStringList again = filesIn(list.currentTask()->outputPath, "dsf");
    const QStringList expected = filesIn(m_dir->filePath("other"), "dsf");
    QCOMPARE(again.size(), 2);
    QCOMPARE(expected.size(), 2);
    for (int i = 0; i < 2; ++i) {
        QVERIFY(contents(files.at(i)) == contents(expected.at(i)));
        QVERIFY(contents(again.at(i)) == contents(expected.at(i)));
    }
    list.clear();
}

void TestConvertList::failsWithTheCopy()
{
    HeldCopy held(*m_dir, "copy.iso");
    ConvertList list;
    list.addTasks({held.task(*m_dir, DSD_FORMAT_DSF),
                   task(*m_dir, writeDisc(*m_dir, "a.iso"), DSD_FORMAT_DSF, "two")});
    QSignalSpy stopped(&list, &ConvertList::stopped);
    list.start();
    QTRY_VERIFY(list.currentTask()->stats.progress().totalPercent > 0.0);
    held.fail();
    QVERIFY(stopped.count() == 1 || stopped.wait(60000));
    QCOMPARE(list.countWithStatus(ConversionTask::Failed), 1);
    QCOMPARE(list.countWithStatus(ConversionTask::Finished), 1);
    select(list, 0);
    QCOMPARE(list.currentTask()->error, held.copy->failure());
    QVERIFY(!held.copy->failure().isEmpty());

    /* An older image with this name is not taken for the copy */
    writeDisc(*m_dir, "copy.iso");
    list.retryFailed();
    QTRY_VERIFY(!list.isBusy());
    QCOMPARE(list.countWithStatus(ConversionTask::Failed), 1);
    list.clear();
}

void TestConvertList::stopsWithoutTheCopy()
{
    HeldCopy held(*m_dir, "copy.iso");
    ConvertList list;
    list.addTasks({held.task(*m_dir, DSD_FORMAT_DSF)});
    QSignalSpy stopped(&list, &ConvertList::stopped);
    list.start();
    QTRY_VERIFY(list.currentTask()->stats.progress().totalPercent > 0.0);
    list.stop();
    QVERIFY(stopped.count() == 1 || stopped.wait(60000));
    QCOMPARE(list.countWithStatus(ConversionTask::Queued), 1);
    QCOMPARE(held.copy->wait(0), SACD_COPY_RUNNING);

    held.open();
    QCOMPARE(held.copy->wait(60000), SACD_COPY_COMPLETE);
    QVERIFY(convertAll(list));
    QCOMPARE(list.countWithStatus(ConversionTask::Finished), 1);
    list.clear();
}

void TestConvertList::continuesAfterFailure()
{
    ConvertList list;
    list.addTasks({missingTask("gone.iso", "one"),
                   task(*m_dir, writeDisc(*m_dir, "a.iso"), DSD_FORMAT_DSF, "two")});
    QSignalSpy started(&list, &ConvertList::started);
    QSignalSpy stopped(&list, &ConvertList::stopped);
    list.start();
    QVERIFY(stopped.wait(60000));
    QCOMPARE(started.count(), 1);
    QCOMPARE(stopped.first().at(0).toBool(), false);
    QVERIFY(!list.isBusy());
    QCOMPARE(list.countWithStatus(ConversionTask::Failed), 1);
    QCOMPARE(list.countWithStatus(ConversionTask::Finished), 1);

    select(list, 0);
    QCOMPARE(list.currentTask()->status, ConversionTask::Failed);
    QVERIFY(!list.currentTask()->error.isEmpty());
}

void TestConvertList::retriesOnlyFailedTasks()
{
    ConvertList list;
    const DsdPipeParameters good = task(*m_dir, writeDisc(*m_dir, "a.iso"), DSD_FORMAT_DSF, "two");
    list.addTasks({missingTask("gone.iso", "one"), good});
    QVERIFY(convertAll(list));

    writeDisc(*m_dir, "gone.iso");
    QSignalSpy stopped(&list, &ConvertList::stopped);
    list.retryFailed();
    QVERIFY(stopped.wait(60000));
    QCOMPARE(list.countWithStatus(ConversionTask::Finished), 2);
    /* A second conversion would have a folder of its own */
    QCOMPARE(QDir(good.outputDir).entryList(QDir::Dirs | QDir::NoDotAndDotDot).size(), 1);
}

void TestConvertList::convertsInListOrder()
{
    ConvertList list;
    list.addTasks({task(*m_dir, writeDisc(*m_dir, "a.iso"), DSD_FORMAT_DSF, "one"),
                   task(*m_dir, writeDisc(*m_dir, "b.iso"), DSD_FORMAT_DSF, "two")});
    auto *tree = list.findChild<QTreeWidget *>();
    QCOMPARE(tree->dragDropMode(), QAbstractItemView::InternalMove);
    tree->insertTopLevelItem(0, tree->takeTopLevelItem(1)); /* as a drop does */

    list.start();
    QVERIFY(list.currentTask());
    QVERIFY(list.currentTask()->param.source.endsWith("b.iso"));
}

void TestConvertList::protectsRunningTask()
{
    ConvertList list;
    list.addTasks({task(*m_dir, writeDisc(*m_dir, "a.iso"), DSD_FORMAT_DSF, "one"),
                   task(*m_dir, writeDisc(*m_dir, "b.iso"), DSD_FORMAT_DSF, "two")});
    list.start(); /* the end is reported by the event loop, which does not run yet */
    select(list, 0);
    QVERIFY(list.currentTask()->isActive());
    QVERIFY(!list.canChangeSelection());
    list.removeSelectedItems();
    QCOMPARE(list.count(), 2);
    list.retrySelectedItems();
    QVERIFY(list.currentTask()->isActive());

    select(list, 1);
    QVERIFY(list.canChangeSelection());
    list.clear();
    QCOMPARE(list.count(), 1);
    QVERIFY(list.currentTask()->isActive());
}

void TestConvertList::stops()
{
    ConvertList list;
    list.addTasks({task(*m_dir, writeDisc(*m_dir, "a.iso"), DSD_FORMAT_DSF, "one"),
                   task(*m_dir, writeDisc(*m_dir, "b.iso"), DSD_FORMAT_DSF, "two")});
    QSignalSpy stopped(&list, &ConvertList::stopped);
    list.start();
    list.stop();
    QCOMPARE(list.currentTask()->status, ConversionTask::Stopping);
    QVERIFY(stopped.wait(60000));
    QCOMPARE(stopped.first().at(0).toBool(), true);
    QVERIFY(!list.isBusy());
    QVERIFY(list.countWithStatus(ConversionTask::Queued) >= 1);
    QCOMPARE(list.countWithStatus(ConversionTask::Failed), 0);

    QVERIFY(convertAll(list));
    QCOMPARE(list.countWithStatus(ConversionTask::Finished), 2);
}

void TestConvertList::removesTasks()
{
    ConvertList list;
    const DsdPipeParameters param = task(*m_dir, writeDisc(*m_dir, "a.iso"), DSD_FORMAT_DSF);
    list.addTasks({param, missingTask("gone.iso", "one")});
    QVERIFY(convertAll(list));
    list.addTasks({param});

    list.removeCompletedItems();
    QCOMPARE(list.count(), 2);
    QCOMPARE(list.countWithStatus(ConversionTask::Finished), 0);
    select(list, 0);
    list.removeSelectedItems();
    QCOMPARE(list.count(), 1);
    QCOMPARE(list.countWithStatus(ConversionTask::Queued), 1);
}

/* The panel is updated at every change, as the main window does */
void TestConvertList::showsEveryState()
{
    ConvertList list;
    DetailsPanel panel;
    panel.show();
    connect(&list, &ConvertList::tasksChanged, &panel,
            [&]() { panel.showTask(list.currentTask()); });
    connect(&list, &ConvertList::itemSelectionChanged, &panel,
            [&]() { panel.showTask(list.currentTask()); });
    list.addTasks({missingTask("gone.iso", "one"),
                   task(*m_dir, writeDisc(*m_dir, "a.iso"), DSD_FORMAT_DSF | DSD_FORMAT_FLAC,
                        "two")});
    QVERIFY(convertAll(list));

    select(list, 0);
    const QString error = list.currentTask()->error;
    QList<QLabel *> labels = panel.findChildren<QLabel *>();
    QVERIFY(std::any_of(labels.begin(), labels.end(), [&](const QLabel *label) {
        return label->isVisible() && label->text().contains(error);
    }));
    list.clear();
    QCOMPARE(list.count(), 0);
}

QTEST_MAIN(TestConvertList)
#include "test_convertlist.moc"
