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

#include "fakeoutput.h"
#include "fixtures.h"
#include "pipeline/outputsettings.h"
#include "pipeline/session.h"
#include "ui/mainwindow.h"

#include <QAction>
#include <QDropEvent>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QMessageBox>
#include <QMimeData>
#include <QPushButton>
#include <QSettings>
#include <QSignalSpy>
#include <QTest>
#include <QTimer>
#include <QTreeView>
#include <QUrl>

using namespace Fixtures;

/** The whole program, from opening albums to their files */
class TestMainWindow : public QObject
{
    Q_OBJECT
private slots:
    void init();
    void cleanup();
    void listensAndConverts();
    void convertsSeveralAlbums();
    void addsWithoutConverting();
    void asksAboutAlbumsInTheQueue();
    void convertsChosenTracks();
    void explainsWhatIsMissing();
    void explainsUnreadableFile();
    void explainsEmptyFolder();
    void copiesAndConverts();
    void readsReplacedImageAgain();
    void showsLooseFilesAsOneAlbum();
    void selectsNeighbourAfterClosing();
    void asksBeforeItCloses();
    void tellsTheEndOfAConversion();

private:
    QString disc(const QByteArray &title, int multichannelTracks = 0)
    {
        Disc disc;
        disc.title = title;
        disc.multichannelTracks = multichannelTracks;
        return writeDisc(*m_dir, title + ".iso", disc);
    }

    /** Drop files on the window, and wait until they are read */
    void open(const QStringList &paths)
    {
        QMimeData data;
        QList<QUrl> urls;
        for (const QString &path : paths)
            urls << QUrl::fromLocalFile(path);
        data.setUrls(urls);
        QDragEnterEvent enter(QPoint(10, 10), Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
        QDropEvent drop(QPointF(10, 10), Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
        QSignalSpy opened(&m_session->library, &DiscLibrary::opened);
        QCoreApplication::sendEvent(m_window.data(), &enter);
        QVERIFY(enter.isAccepted());
        QCoreApplication::sendEvent(m_window.data(), &drop);
        QVERIFY(opened.count() == 1 || opened.wait(30000));
        QTRY_VERIFY(!m_session->library.isReading());
    }

    template<typename Widget> Widget *find(const char *name) const
    {
        return m_window->findChild<Widget *>(QLatin1String(name));
    }

    void click(const char *name) const
    {
        auto *button = find<QPushButton>(name);
        QVERIFY2(button && button->isVisible() && button->isEnabled(), name);
        button->click();
    }

    QString textOf(const char *name) const { return find<QLabel>(name)->text(); }

    /** Names of the albums that are selected in the sidebar */
    QStringList selected() const
    {
        QStringList names;
        const auto *view = find<QListView>("albums");
        for (int row = 0; row < view->model()->rowCount(); ++row) {
            const QModelIndex index = view->model()->index(row, 0);
            if (view->selectionModel()->isSelected(index))
                names << index.data().toString();
        }
        return names;
    }

    /** Press a button of the message box that opens next; stores its text */
    void answer(const QString &button)
    {
        m_question.clear();
        QTimer::singleShot(0, this, [this, button] {
            auto *box = m_window->findChild<QMessageBox *>();
            QVERIFY(box);
            m_question = box->text();
            const QList<QAbstractButton *> buttons = box->buttons();
            for (QAbstractButton *each : buttons) {
                if (each->text().remove('&') == button) {
                    each->click();
                    return;
                }
            }
            box->reject();
            QFAIL("The message box does not have this button");
        });
    }

    void waitForQueue()
    {
        QTRY_VERIFY_WITH_TIMEOUT(!m_session->queue.isBusy(), 60000);
    }

    QStringList results() const { return filesIn(m_dir->filePath("out"), "dsf"); }

    QScopedPointer<QTemporaryDir> m_dir;
    QScopedPointer<QSettings> m_settings;
    QScopedPointer<FakeOutput> m_output;
    QScopedPointer<Session> m_session;
    QScopedPointer<MainWindow> m_window;
    QString m_question;
};

void TestMainWindow::init()
{
    QTest::failOnWarning(QRegularExpression("There is no icon|QObject::connect"));
    m_dir.reset(new QTemporaryDir);
    useSettings(*m_dir);
    DsdPipeParameters format;
    format.outputFormats = DSD_FORMAT_DSF;
    format.outputDir = m_dir->filePath("out");
    OutputSettings::save(format);

    m_settings.reset(new QSettings);
    m_output.reset(new FakeOutput);
    m_session.reset(new Session(*m_output, *m_settings));
    m_window.reset(new MainWindow(*m_session));
    m_window->show();
}

void TestMainWindow::cleanup()
{
    m_window.reset();
    m_session.reset();
    m_settings.reset();
}

void TestMainWindow::listensAndConverts()
{
    QVERIFY(find<QPushButton>("openFiles")->isVisible());
    open({disc("First")});
    QCOMPARE(selected(), QStringList{"First"});
    QCOMPARE(textOf("title"), QString("First"));

    auto *tracks = find<QTreeView>("tracks");
    QCOMPARE(tracks->model()->rowCount(), 2);
    tracks->setCurrentIndex(tracks->model()->index(1, 3));
    QTest::keyClick(tracks, Qt::Key_Return);
    QTRY_VERIFY(m_output->isPlaying);
    QCOMPARE(m_session->discPlayer.track(), 1);
    QCOMPARE(textOf("playingTitle"), QString("Track 2"));

    /* It plays on, and the album stays in view */
    click("convert");
    QVERIFY(m_session->queue.isBusy());
    QCOMPARE(textOf("title"), QString("First"));
    waitForQueue();
    QCOMPARE(m_session->queue.countOf(ConversionTask::Finished), 1);
    QCOMPARE(results().size(), 2);
    QCOMPARE(m_session->player.state(), Player::State::Playing);
}

void TestMainWindow::convertsSeveralAlbums()
{
    open({disc("First"), writeGarbage(*m_dir, "broken.iso"), disc("Second")});
    QCOMPARE(selected().size(), 3);
    QVERIFY(find<QWidget>("selection")->isVisible());
    QVERIFY(textOf("skipped").contains("broken.iso"));
    click("convert");
    waitForQueue();
    QCOMPARE(m_session->queue.countOf(ConversionTask::Finished), 2);
    QCOMPARE(results().size(), 4);
}

void TestMainWindow::addsWithoutConverting()
{
    open({disc("First")});
    click("addToQueue");
    QCOMPARE(m_session->queue.count(), 1);
    QVERIFY(!m_session->queue.isBusy());

    find<QAction>("showQueue")->trigger();
    QVERIFY(find<QTreeView>("tasks")->isVisible());
    QVERIFY(selected().isEmpty());
    QVERIFY(!find<QAction>("closeAlbum")->isEnabled());
    find<QAction>("startQueue")->trigger();
    waitForQueue();
    QCOMPARE(results().size(), 2);
}

void TestMainWindow::asksAboutAlbumsInTheQueue()
{
    open({disc("First")});
    click("addToQueue");
    answer("Cancel");
    click("addToQueue");
    QVERIFY(m_question.contains("First"));
    QCOMPARE(m_session->queue.count(), 1);
    answer("Add Again");
    click("addToQueue");
    QCOMPARE(m_session->queue.count(), 2);

    open({disc("Second")});
    find<QListView>("albums")->selectAll();
    answer("Leave Out");
    click("addToQueue");
    QVERIFY(!m_question.contains("Second"));
    QCOMPARE(m_session->queue.count(), 3);
    QCOMPARE(m_session->queue.at(2).title(), QString("Second"));

    /* What has been converted can be added again */
    m_session->queue.start();
    waitForQueue();
    m_question.clear();
    click("addToQueue");
    QCOMPARE(m_session->queue.count(), 5);
}

void TestMainWindow::convertsChosenTracks()
{
    open({disc("First", 2)});
    auto *tracks = find<QTreeView>("tracks");
    QCOMPARE(tracks->model()->rowCount(), 2);
    QTest::mouseClick(tracks->viewport(), Qt::LeftButton, {},
                      tracks->visualRect(tracks->model()->index(0, 0)).center());
    click("addToQueue");
    const ConversionTask &task = m_session->queue.at(0);
    QCOMPARE(task.param.selectedTrackCount(), 1);
    QVERIFY(task.param.isTrackSelected(2));

    /* The box over the ticks: first all tracks, then none */
    const Album &album = m_session->library.at(0);
    QWidget *header = tracks->header()->viewport();
    const QPoint box(tracks->header()->sectionSize(0) / 2, header->height() / 2);
    QTest::mouseClick(header, Qt::LeftButton, {}, box);
    QVERIFY(album.shownTracks().at(0).isChosen && album.shownTracks().at(1).isChosen);
    QTest::mouseClick(header, Qt::LeftButton, {}, box);
    QVERIFY(!find<QPushButton>("convert")->isEnabled());
    QVERIFY(!find<QAction>("convertAlbums")->isEnabled());
    find<QAction>("tickAll")->trigger();
    QVERIFY(find<QPushButton>("convert")->isEnabled());
}

void TestMainWindow::explainsWhatIsMissing()
{
    DsdPipeParameters format = OutputSettings::load();
    format.outputFormats = DSD_FORMAT_NONE;
    OutputSettings::save(format);
    m_window.reset(new MainWindow(*m_session));
    m_window->show();
    open({disc("First")});
    QVERIFY(!find<QPushButton>("convert")->isEnabled());
    QVERIFY(textOf("detail").contains("format"));
}

void TestMainWindow::explainsUnreadableFile()
{
    const QString path = writeGarbage(*m_dir, "broken.iso");
    open({path});
    QVERIFY(find<QPushButton>("readAgain")->isVisible());
    QVERIFY(textOf("message").contains(m_session->library.at(0).error));
    QVERIFY(!find<QPushButton>("convert")->isVisible());

    /* The download has ended since */
    Disc contents;
    contents.title = "Complete";
    writeDisc(*m_dir, "broken.iso", contents);
    click("readAgain");
    QTRY_VERIFY(!m_session->library.isReading());
    QCOMPARE(textOf("title"), QString("Complete"));
    QVERIFY(find<QPushButton>("convert")->isVisible());
}

void TestMainWindow::explainsEmptyFolder()
{
    QVERIFY(QDir(m_dir->path()).mkdir("empty"));
    open({m_dir->filePath("empty")});
    const auto *box = m_window->findChild<QMessageBox *>();
    QVERIFY(box && box->isVisible());
    QCOMPARE(m_session->library.count(), 0);
}

void TestMainWindow::copiesAndConverts()
{
    const QString source = disc("First");
    const QString copy = m_dir->filePath("copy.iso");
    open({source});
    QSignalSpy notified(m_window.data(), &MainWindow::notified);
    QTimer::singleShot(0, this, [&] {
        auto *dialog = m_window->findChild<QDialog *>();
        QVERIFY(dialog);
        dialog->findChild<QLineEdit *>("path")->setText(m_dir->filePath("copy"));
        dialog->accept();
    });
    find<QAction>("copyAlbum")->trigger();
    QVERIFY(m_session->copier.isCopying());
    QVERIFY(find<QPushButton>("cancelCopy")->isVisible());
    QVERIFY(!find<QAction>("closeAlbum")->isEnabled());

    /* The album can be converted meanwhile */
    click("convert");
    QTRY_VERIFY_WITH_TIMEOUT(!m_session->copier.isCopying(), 60000);
    waitForQueue();
    QVERIFY(contentsOf(copy) == contentsOf(source));
    QCOMPARE(results().size(), 2);
    QCOMPARE(notified.count(), 2);
    QVERIFY(!find<QPushButton>("cancelCopy")->isVisible());
    QVERIFY(find<QAction>("closeAlbum")->isEnabled());
}

void TestMainWindow::readsReplacedImageAgain()
{
    const QString first = disc("First");
    const QString second = disc("Second");
    open({second, first});
    QCOMPARE(m_session->library.at(0).name(), QString("Second"));
    m_session->copyAlbum(m_session->library.at(1).id, second);
    QTRY_VERIFY_WITH_TIMEOUT(!m_session->copier.isCopying(), 60000);
    QTRY_VERIFY(!m_session->library.isReading());
    QCOMPARE(m_session->library.count(), 2);
    QCOMPARE(m_session->library.at(0).name(), QString("First"));
}

/** Each file is an entry until its tags are read */
void TestMainWindow::showsLooseFilesAsOneAlbum()
{
    writeTracks(*m_dir, "album");
    open({m_dir->filePath("album")});
    QCOMPARE(m_session->library.count(), 1);
    QCOMPARE(selected(), QStringList{"Test album"});
    QCOMPARE(find<QTreeView>("tracks")->model()->rowCount(), 2);
}

void TestMainWindow::selectsNeighbourAfterClosing()
{
    open({disc("First")});
    open({disc("Second")});
    open({disc("Third")});
    QCOMPARE(selected(), QStringList{"Third"});
    find<QAction>("closeAlbum")->trigger();
    QCOMPARE(selected(), QStringList{"Second"});
    find<QAction>("closeAlbum")->trigger();
    find<QAction>("closeAlbum")->trigger();
    QCOMPARE(m_session->library.count(), 0);
    QVERIFY(find<QPushButton>("openFiles")->isVisible());
}

void TestMainWindow::asksBeforeItCloses()
{
    Disc contents;
    contents.stereoTracks = 8;
    contents.framesPerTrack = 750;
    open({writeDisc(*m_dir, "long.iso", contents)});
    click("convert");
    answer("No");
    QVERIFY(!m_window->close());
    QVERIFY(!m_question.isEmpty());
    QVERIFY(m_session->queue.isBusy());
    answer("Yes");
    QVERIFY(m_window->close());
    waitForQueue();
    QCOMPARE(m_session->queue.at(0).status, ConversionTask::Queued);

    /* There is nothing to lose now */
    m_window->show();
    QVERIFY(m_window->close());
}

void TestMainWindow::tellsTheEndOfAConversion()
{
    const QString gone = disc("Gone");
    open({disc("First"), gone});
    QSignalSpy notified(m_window.data(), &MainWindow::notified);
    QVERIFY(QFile::remove(gone));
    click("convert");
    QVERIFY(m_window->windowTitle().contains("1/2"));
    waitForQueue();
    QCOMPARE(notified.count(), 1);
    QCOMPARE(notified.first().at(1).toBool(), true);

    find<QAction>("showQueue")->trigger();
    notified.clear();
    find<QAction>("removeFinished")->trigger();
    QCOMPARE(m_session->queue.count(), 1);
    disc("Gone");
    find<QAction>("retryFailed")->trigger();
    waitForQueue();
    QCOMPARE(notified.count(), 1);
    QCOMPARE(notified.first().at(1).toBool(), false);
}

QTEST_MAIN(TestMainWindow)
#include "test_mainwindow.moc"
