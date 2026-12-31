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
#include "ui/addtaskdialog.h"
#include "ui/optionsdialog.h"
#include "ui/outputoptionswidget.h"

#include <libdsdpipe/dsdpipe.h>

#include <QComboBox>
#include <QListWidget>
#include <QPushButton>
#include <QRadioButton>
#include <QTest>
#include <QTreeWidget>

using namespace Fixtures;

class TestAddTaskDialog : public QObject
{
    Q_OBJECT
private slots:
    void init()
    {
        m_dir.reset(new QTemporaryDir);
        useSettings(*m_dir);
        saveDefaults(DSD_FORMAT_DSF);
    }
    void addsSeveralFiles();
    void keepsChoicesOfEachFile();
    void offersOnlyExistingAreas();
    void startsWithPreferredArea();
    void addsBothAreas();
    void searchesFolders();
    void needsFormatAndTracks();
    void closesWhileReading();
    void addsCopy();

private:
    QScopedPointer<QTemporaryDir> m_dir;

    void saveDefaults(uint32_t formats)
    {
        DsdPipeParameters param;
        param.outputFormats = formats;
        param.outputDir = m_dir->filePath("out");
        OutputOptionsWidget::saveDefaults(param);
    }
    static bool canAdd(const AddTaskDialog &dialog)
    {
        return dialog.findChild<QPushButton *>("add")->isEnabled();
    }
    static void showFile(const AddTaskDialog &dialog, int row)
    {
        dialog.findChild<QListWidget *>()->setCurrentRow(row);
    }
    static void chooseArea(const AddTaskDialog &dialog, const QString &name)
    {
        /* The buttons of the file that was shown before can still exist, but are hidden */
        QCoreApplication::processEvents();
        const QList<QRadioButton *> buttons = dialog.findChildren<QRadioButton *>();
        for (QRadioButton *button : buttons) {
            if (button->isVisible() && button->text().startsWith(name)) {
                button->click();
                return;
            }
        }
        QFAIL("The area cannot be chosen");
    }
    static void setTrackSelected(const AddTaskDialog &dialog, int row, bool selected)
    {
        dialog.findChild<QTreeWidget *>()->topLevelItem(row)->setCheckState(
            0, selected ? Qt::Checked : Qt::Unchecked);
    }
};

void TestAddTaskDialog::addsSeveralFiles()
{
    const QString first = writeDisc(*m_dir, "a.iso");
    const QString bad = writeGarbage(*m_dir, "bad.iso");
    const QString second = writeDisc(*m_dir, "b.iso");

    AddTaskDialog dialog;
    dialog.addPaths({first, bad, second, first});
    QVERIFY(!canAdd(dialog));
    QTRY_VERIFY(canAdd(dialog));

    /* The unreadable one stays in the list, the double one does not */
    QCOMPARE(dialog.findChild<QListWidget *>()->count(), 3);
    const QList<DsdPipeParameters> list = dialog.parameters();
    QCOMPARE(list.size(), 2);
    QCOMPARE(list.at(0).source, first);
    QCOMPARE(list.at(1).source, second);
    QCOMPARE(list.at(0).outputFormats, uint32_t(DSD_FORMAT_DSF));
    QCOMPARE(list.at(0).outputDir, m_dir->filePath("out"));
    QCOMPARE(list.at(0).disc.title, QString("Test album"));
    QCOMPARE(list.at(0).selectedTrackCount(), 2);
}

void TestAddTaskDialog::keepsChoicesOfEachFile()
{
    Disc disc;
    disc.multichannelTracks = 3;
    AddTaskDialog dialog;
    dialog.show(); /* only visible buttons can be clicked */
    dialog.addPaths({writeDisc(*m_dir, "a.iso", disc), writeDisc(*m_dir, "b.iso", disc)});
    QTRY_VERIFY(canAdd(dialog));

    setTrackSelected(dialog, 0, false);
    showFile(dialog, 1);
    chooseArea(dialog, "Multichannel");
    QCOMPARE(dialog.findChild<QTreeWidget *>()->topLevelItemCount(), 3);
    setTrackSelected(dialog, 2, false);
    showFile(dialog, 0);

    const QList<DsdPipeParameters> list = dialog.parameters();
    QCOMPARE(list.size(), 2);
    QCOMPARE(list.at(0).channelType, int(DSDPIPE_CHANNEL_STEREO));
    QCOMPARE(list.at(0).selectedTrackCount(), 1);
    QVERIFY(list.at(0).isTrackSelected(2));
    QCOMPARE(list.at(1).channelType, int(DSDPIPE_CHANNEL_MULTICHANNEL));
    QCOMPARE(list.at(1).selectedTrackCount(), 2);
    QVERIFY(!list.at(1).isTrackSelected(3));
    /* Shown again as it was left */
    QCOMPARE(dialog.findChild<QTreeWidget *>()->topLevelItem(0)->checkState(0), Qt::Unchecked);
}

void TestAddTaskDialog::offersOnlyExistingAreas()
{
    Disc disc;
    disc.stereoTracks = 0;
    disc.multichannelTracks = 1;
    AddTaskDialog dialog;
    dialog.addPaths({writeDisc(*m_dir, "a.iso", disc)});
    QTRY_VERIFY(canAdd(dialog));
    QVERIFY(dialog.findChildren<QRadioButton *>().isEmpty());
    QCOMPARE(dialog.parameters().first().channelType, int(DSDPIPE_CHANNEL_MULTICHANNEL));
}

void TestAddTaskDialog::startsWithPreferredArea()
{
    OptionsDialog options;
    auto *area = options.findChild<QComboBox *>("area");
    area->setCurrentIndex(area->findData(int(DSDPIPE_CHANNEL_MULTICHANNEL)));
    options.accept();
    QCOMPARE(OptionsDialog().findChild<QComboBox *>("area")->currentIndex(), area->currentIndex());

    Disc both;
    both.multichannelTracks = 1;
    AddTaskDialog dialog;
    dialog.addPaths({writeDisc(*m_dir, "a.iso", both), writeDisc(*m_dir, "b.iso")});
    QTRY_VERIFY(canAdd(dialog));
    const QList<DsdPipeParameters> list = dialog.parameters();
    QCOMPARE(list.at(0).channelType, int(DSDPIPE_CHANNEL_MULTICHANNEL));
    QCOMPARE(list.at(1).channelType, int(DSDPIPE_CHANNEL_STEREO));
}

void TestAddTaskDialog::addsBothAreas()
{
    OptionsDialog options;
    auto *area = options.findChild<QComboBox *>("area");
    area->setCurrentIndex(area->findData(OptionsDialog::BOTH_AREAS));
    options.accept();

    Disc both;
    both.multichannelTracks = 3;
    AddTaskDialog dialog;
    dialog.show();
    dialog.addPaths({writeDisc(*m_dir, "a.iso", both), writeDisc(*m_dir, "b.iso")});
    QTRY_VERIFY(canAdd(dialog));
    QCOMPARE(dialog.findChild<QTreeWidget *>()->topLevelItemCount(), 5);

    /* Row 2 is the first multichannel track */
    setTrackSelected(dialog, 2, false);
    QList<DsdPipeParameters> list = dialog.parameters();
    QCOMPARE(list.size(), 3);
    QCOMPARE(list.at(0).channelType, int(DSDPIPE_CHANNEL_STEREO));
    QCOMPARE(list.at(0).selectedTrackCount(), 2);
    QCOMPARE(list.at(1).channelType, int(DSDPIPE_CHANNEL_MULTICHANNEL));
    QCOMPARE(list.at(1).selectedTrackCount(), 2);
    QVERIFY(!list.at(1).isTrackSelected(1));
    QVERIFY(list.at(0).albumFolder);
    QVERIFY(list.at(0).albumFolder == list.at(1).albumFolder);
    QVERIFY(!list.at(2).albumFolder);

    /* An area without tracks is not converted, and the other needs no folder of its own */
    setTrackSelected(dialog, 0, false);
    setTrackSelected(dialog, 1, false);
    list = dialog.parameters();
    QCOMPARE(list.size(), 2);
    QCOMPARE(list.at(0).channelType, int(DSDPIPE_CHANNEL_MULTICHANNEL));
    QVERIFY(!list.at(0).albumFolder);

    chooseArea(dialog, "Stereo");
    QCOMPARE(dialog.findChild<QTreeWidget *>()->topLevelItemCount(), 2);
    QCOMPARE(dialog.parameters().size(), 1);
    chooseArea(dialog, "Both");
    QCOMPARE(dialog.findChild<QTreeWidget *>()->topLevelItemCount(), 5);
}

void TestAddTaskDialog::searchesFolders()
{
    writeDisc(*m_dir, "music/Disc 10.iso");
    writeDisc(*m_dir, "music/Disc 2.iso");
    writeDisc(*m_dir, "music/more/Extra.ISO");
    writeGarbage(*m_dir, "music/notes.txt");

    AddTaskDialog dialog;
    dialog.addPaths({m_dir->filePath("music")});
    QTRY_VERIFY(canAdd(dialog));
    const QList<DsdPipeParameters> list = dialog.parameters();
    QCOMPARE(list.size(), 3);
    QVERIFY(list.at(0).source.endsWith("Disc 2.iso"));
    QVERIFY(list.at(1).source.endsWith("Disc 10.iso"));
}

void TestAddTaskDialog::needsFormatAndTracks()
{
    const QString path = writeDisc(*m_dir, "a.iso");
    {
        AddTaskDialog dialog;
        dialog.addPaths({path});
        QTRY_VERIFY(canAdd(dialog));
        setTrackSelected(dialog, 0, false);
        QVERIFY(canAdd(dialog));
        setTrackSelected(dialog, 1, false);
        QVERIFY(!canAdd(dialog));
        QVERIFY(dialog.parameters().isEmpty());
        setTrackSelected(dialog, 1, true);
        QVERIFY(canAdd(dialog));
    }
    saveDefaults(DSD_FORMAT_NONE);
    AddTaskDialog dialog;
    dialog.addPaths({path});
    QTRY_COMPARE(dialog.parameters().size(), 1);
    QVERIFY(!canAdd(dialog));
}

/** Nothing is read, because the drive cannot be opened twice */
void TestAddTaskDialog::addsCopy()
{
    Disc disc;
    disc.multichannelTracks = 3;
    HeldCopy held(*m_dir, "copy.iso", disc);
    AddTaskDialog dialog;
    dialog.show();
    dialog.addCopy(held.path, held.disc, held.copy);
    QVERIFY(canAdd(dialog));
    dialog.addPaths({writeDisc(*m_dir, "a.iso")});
    QTRY_VERIFY(canAdd(dialog));

    showFile(dialog, 0);
    chooseArea(dialog, "Multichannel");
    setTrackSelected(dialog, 0, false);
    const QList<DsdPipeParameters> list = dialog.parameters();
    QCOMPARE(list.size(), 2);
    QCOMPARE(list.at(0).source, held.path);
    QVERIFY(list.at(0).copy == held.copy);
    QCOMPARE(list.at(0).channelType, int(DSDPIPE_CHANNEL_MULTICHANNEL));
    QCOMPARE(list.at(0).selectedTrackCount(), 2);
    QVERIFY(!list.at(1).copy);
}

void TestAddTaskDialog::closesWhileReading()
{
    QStringList paths;
    for (int i = 0; i < 20; ++i)
        paths << writeDisc(*m_dir, QString("%1.iso").arg(i));
    {
        AddTaskDialog dialog;
        dialog.addPaths(paths);
    }
    {
        AddTaskDialog dialog;
        dialog.addPaths(paths);
        QTRY_VERIFY(dialog.findChild<QListWidget *>()->count() == paths.size());
    }
    QCoreApplication::processEvents(); /* nothing may arrive any more */
}

QTEST_MAIN(TestAddTaskDialog)
#include "test_addtaskdialog.moc"
