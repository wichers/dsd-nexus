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
#include "pipeline/conversionqueue.h"
#include "ui/outputdialog.h"
#include "ui/queuepage.h"

#include <QAction>
#include <QCheckBox>
#include <QLabel>
#include <QMessageBox>
#include <QMenu>
#include <QPushButton>
#include <QSignalSpy>
#include <QTest>
#include <QTimer>
#include <QTreeView>

using namespace Fixtures;

/** The page with the tasks and the details of one of them */
class TestQueuePage : public QObject
{
    Q_OBJECT
private slots:
    void init()
    {
        QTest::failOnWarning(QRegularExpression("There is no icon"));
        m_dir.reset(new QTemporaryDir);
        useSettings(*m_dir);
        m_queue.reset(new ConversionQueue);
        m_page.reset(new QueuePage(*m_queue));
        m_page->resize(800, 600);
        m_page->show();
    }
    void cleanup()
    {
        m_page.reset();
        m_queue.reset();
    }
    void showsTheImportantTask();
    void changesTracksOfQueuedTask();
    void changesSettingsOfSelectedTasks();
    void explainsTaskThatStartedMeanwhile();
    void showsResults();
    void offersOnlyWhatIsPossible();
    void leavesKeysToOtherPages();

private:
    DsdPipeParameters taskOf(const QByteArray &title, int tracks = 2)
    {
        Disc disc;
        disc.title = title;
        disc.stereoTracks = tracks;
        return task(*m_dir, writeDisc(*m_dir, title + ".iso", disc), DSD_FORMAT_DSF, title);
    }

    void select(const QList<int> &rows)
    {
        auto *view = m_page->findChild<QTreeView *>("tasks");
        view->clearSelection();
        for (const int row : rows) {
            view->selectionModel()->select(m_queue->index(row, 0),
                                           QItemSelectionModel::Select | QItemSelectionModel::Rows);
        }
    }

    void convertAll()
    {
        QSignalSpy stopped(m_queue.data(), &ConversionQueue::stopped);
        m_queue->start();
        QVERIFY(stopped.count() == 1 || stopped.wait(60000));
    }

    QAction *action(const char *name) const { return m_page->findChild<QAction *>(name); }

    QString shownTexts() const
    {
        QStringList texts;
        const QList<QLabel *> labels = m_page->findChildren<QLabel *>();
        for (const QLabel *label : labels) {
            if (label->isVisible())
                texts << label->text();
        }
        return texts.join('\n');
    }

    QScopedPointer<QTemporaryDir> m_dir;
    QScopedPointer<ConversionQueue> m_queue;
    QScopedPointer<QueuePage> m_page;
};

/** The selected task; without one, the task that runs */
void TestQueuePage::showsTheImportantTask()
{
    DsdPipeParameters gone = taskOf("gone");
    QFile::remove(gone.source);
    m_queue->add({gone, taskOf("First"), taskOf("Second")});
    QVERIFY(shownTexts().contains("gone"));

    m_queue->start();
    QTRY_VERIFY_WITH_TIMEOUT(m_queue->at(0).hasEnded(), 30000);
    if (m_queue->at(1).isActive())
        QVERIFY(shownTexts().contains("First"));
    select({2});
    QVERIFY(shownTexts().contains("Second"));
    QTRY_VERIFY_WITH_TIMEOUT(!m_queue->isBusy(), 60000);
    QVERIFY(shownTexts().contains("Second"));
}

void TestQueuePage::changesTracksOfQueuedTask()
{
    m_queue->add({taskOf("First", 3), taskOf("Second", 2)});
    QList<QCheckBox *> ticks = m_page->findChildren<QCheckBox *>();
    QCOMPARE(ticks.size(), 3);
    ticks.at(1)->click();
    QCOMPARE(m_queue->at(0).param.selectedTrackCount(), 2);
    QVERIFY(!m_queue->at(0).param.isTrackSelected(2));

    /* The last one stays ticked */
    ticks.at(0)->click();
    ticks.at(2)->click();
    QCOMPARE(m_queue->at(0).param.selectedTrackCount(), 1);
    QVERIFY(ticks.at(2)->isChecked());

    select({1});
    ticks = m_page->findChildren<QCheckBox *>();
    QCOMPARE(ticks.size(), 2);
    QVERIFY(ticks.at(0)->isChecked() && ticks.at(1)->isChecked());
}

void TestQueuePage::changesSettingsOfSelectedTasks()
{
    m_queue->add({taskOf("First"), taskOf("Second"), taskOf("Third")});
    select({0, 2});
    QTimer::singleShot(0, this, [this] {
        auto *dialog = m_page->findChild<OutputDialog *>();
        QVERIFY(dialog);
        const QList<QCheckBox *> boxes = dialog->findChildren<QCheckBox *>();
        for (QCheckBox *box : boxes) {
            if (box->text() == "WAV" || box->text() == "DSF")
                box->click();
        }
        dialog->accept();
    });
    action("taskSettings")->trigger();
    QCOMPARE(m_queue->at(0).param.outputFormats, uint32_t(DSD_FORMAT_WAV));
    QCOMPARE(m_queue->at(1).param.outputFormats, uint32_t(DSD_FORMAT_DSF));
    QCOMPARE(m_queue->at(2).param.outputFormats, uint32_t(DSD_FORMAT_WAV));
}

void TestQueuePage::explainsTaskThatStartedMeanwhile()
{
    m_queue->add({taskOf("First"), taskOf("Second")});
    select({0, 1});
    QString explanation;
    QTimer::singleShot(0, this, [&] {
        auto *dialog = m_page->findChild<OutputDialog *>();
        QVERIFY(dialog);
        const QList<QCheckBox *> boxes = dialog->findChildren<QCheckBox *>();
        for (QCheckBox *box : boxes) {
            if (box->text() == "WAV")
                box->click();
        }
        m_queue->start();
        QTimer::singleShot(0, this, [&] {
            auto *box = m_page->findChild<QMessageBox *>();
            QVERIFY(box);
            explanation = box->text();
            box->accept();
        });
        dialog->accept();
    });
    action("taskSettings")->trigger();
    QVERIFY(explanation.contains("First"));
    QCOMPARE(m_queue->at(0).param.outputFormats, uint32_t(DSD_FORMAT_DSF));
    QCOMPARE(m_queue->at(1).param.outputFormats, uint32_t(DSD_FORMAT_DSF | DSD_FORMAT_WAV));
    QTRY_VERIFY_WITH_TIMEOUT(!m_queue->isBusy(), 60000);
}

void TestQueuePage::showsResults()
{
    DsdPipeParameters damaged = taskOf("Damaged");
    DsdPipeParameters gone = taskOf("gone");
    m_queue->add({damaged, gone, taskOf("Good")});
    QVERIFY(QFile::resize(damaged.source, QFileInfo(damaged.source).size() - 100 * 2048));
    QFile::remove(gone.source);
    convertAll();

    select({0});
    QVERIFY(shownTexts().contains("silent spots"));
    QVERIFY(!m_page->findChild<QPushButton *>("retry")->isVisible());
    select({1});
    QVERIFY(shownTexts().contains(m_queue->at(1).error));
    select({2});
    QVERIFY(!shownTexts().contains("silent spots"));
    QVERIFY(shownTexts().contains(QDir::toNativeSeparators(m_queue->at(2).outputPath)));

    taskOf("gone");
    select({1});
    m_page->findChild<QPushButton *>("retry")->click();
    QTRY_VERIFY_WITH_TIMEOUT(!m_queue->isBusy(), 60000);
    QCOMPARE(m_queue->countOf(ConversionTask::Finished), 3);
}

void TestQueuePage::offersOnlyWhatIsPossible()
{
    for (const char *name : {"startQueue", "stopQueue", "retryFailed", "removeFinished", "clearQueue",
                             "taskSettings", "taskFolder", "openOutputFolder", "retryTask", "removeTask"})
        QVERIFY2(!action(name)->isEnabled(), name);

    m_queue->add({taskOf("First"), taskOf("Second")});
    QVERIFY(action("startQueue")->isEnabled());
    QVERIFY(!action("stopQueue")->isEnabled());
    QVERIFY(!action("removeTask")->isEnabled());
    QVERIFY(!action("retryTask")->isEnabled());

    m_queue->start();       /* The end is reported by the event loop, which does not run yet */
    QVERIFY(!action("startQueue")->isEnabled());
    QVERIFY(action("stopQueue")->isEnabled());
    select({0});
    QVERIFY(!action("removeTask")->isEnabled());
    QVERIFY(!action("taskSettings")->isEnabled());
    select({1});
    QVERIFY(action("removeTask")->isEnabled());
    action("removeTask")->trigger();
    QCOMPARE(m_queue->count(), 1);
    QVERIFY(!action("removeTask")->isEnabled());

    QTRY_VERIFY_WITH_TIMEOUT(!m_queue->isBusy(), 60000);
    QVERIFY(action("retryTask")->isEnabled());
    action("removeFinished")->trigger();
    QCOMPARE(m_queue->count(), 0);
}

void TestQueuePage::leavesKeysToOtherPages()
{
    m_queue->add({taskOf("First")});
    select({0});
    QVERIFY(action("removeTask")->isEnabled());
    m_page->hide();
    QVERIFY(!action("removeTask")->isEnabled());
    QVERIFY(action("startQueue")->isEnabled());
    m_page->show();
    QVERIFY(action("removeTask")->isEnabled());
}

QTEST_MAIN(TestQueuePage)
#include "test_queuepage.moc"
