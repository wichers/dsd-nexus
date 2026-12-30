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
    void continuesAfterFailure();
    void retriesOnlyFailedTasks();
    void convertsInListOrder();
    void protectsRunningTask();
    void stops();
    void removesTasks();
    void showsEveryState();
    void keepsPauses();

private:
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

/** The option goes from the options of the program to the converted files */
void TestConvertList::keepsPauses()
{
    Disc disc;
    disc.pauseFrames = 30;
    const DsdPipeParameters without = task(*m_dir, writeDisc(*m_dir, "a.iso", disc),
                                           DSD_FORMAT_DSF, "without");
    DsdPipeParameters with = without;
    with.keepPauses = true;
    with.outputDir = m_dir->filePath("with");
    OutputOptionsWidget::saveDefaults(with);
    OutputOptionsWidget options;
    options.setParameters(OutputOptionsWidget::defaults());
    with.copyConfigurationFrom(options.parameters());

    ConvertList list;
    list.addTasks({without, with});
    QVERIFY(convertAll(list));

    const QStringList plain = filesIn(without.outputDir, "dsf");
    const QStringList paused = filesIn(with.outputDir, "dsf");
    QCOMPARE(plain.size(), 2);
    QCOMPARE(paused.size(), 2);
    QVERIFY(QFileInfo(paused.at(0)).size() > QFileInfo(plain.at(0)).size());
    QCOMPARE(QFileInfo(paused.at(1)).size(), QFileInfo(plain.at(1)).size());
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
