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
#include "pipeline/discsource.h"
#include "ui/addtaskdialog.h"
#include "ui/convertlist.h"
#include "ui/outputoptionswidget.h"

#ifdef HAVE_RIPPER_DAEMON
extern "C" {
#include "ripper_daemon.h"
}
#endif

#include <libdsdpipe/dsdpipe.h>

#include <QFile>
#include <QListWidget>
#include <QPointer>
#include <QPushButton>
#include <QScopeGuard>
#include <QSemaphore>
#include <QSignalSpy>
#include <QTest>
#include <QThread>
#include <QTreeWidget>

#include <atomic>
#include <memory>

using namespace Fixtures;

namespace {
/** Nothing listens there */
const QString NO_SERVER = QStringLiteral("127.0.0.1:1");
}

/** Drives and servers as the source of a conversion */
class TestDiscSource : public QObject
{
    Q_OBJECT
private slots:
    void init()
    {
        m_dir.reset(new QTemporaryDir);
        useSettings(*m_dir);
        DsdPipeParameters param;
        param.outputFormats = DSD_FORMAT_DSF;
        param.outputDir = m_dir->filePath("out");
        OutputOptionsWidget::saveDefaults(param);
    }
    void namesSources();
    void grantsOneUseAtATime();
    void letsWorkWaitForListening();
    void remembersNewestFirst();
    void explainsMissingServer();
    void refusesDiscInUse();
    void deletesDialogAfterReading();
#ifdef HAVE_RIPPER_DAEMON
    void convertsFromServer();
#endif

private:
    QScopedPointer<QTemporaryDir> m_dir;
};

void TestDiscSource::namesSources()
{
    QVERIFY(DiscSource::isDisc("192.168.1.100:2002"));
    QCOMPARE(DiscSource::name("192.168.1.100:2002"), QString("192.168.1.100:2002"));
    QVERIFY(DiscSource::isDisc(DiscSource::exampleDrive()));
    QCOMPARE(DiscSource::name(DiscSource::exampleDrive()), DiscSource::exampleDrive());
    QVERIFY(!DiscSource::isDisc("/music/disc.iso"));
    QCOMPARE(DiscSource::name("/music/disc.iso"), QString("disc.iso"));
}

void TestDiscSource::grantsOneUseAtATime()
{
    const QString server = "player:2002";
    {
        const DiscSource::Claim first(server);
        QVERIFY(first.refusal().isEmpty());
        {
            const DiscSource::Claim second(server);
            QVERIFY(!second.refusal().isEmpty());
        }
        /* A refused claim releases nothing */
        QVERIFY(!DiscSource::Claim(server).refusal().isEmpty());
        QVERIFY(DiscSource::Claim("other:2002").refusal().isEmpty());
    }
    QVERIFY(DiscSource::Claim(server).refusal().isEmpty());

    const DiscSource::Claim file("disc.iso");
    QVERIFY(DiscSource::Claim("disc.iso").refusal().isEmpty());
}

void TestDiscSource::letsWorkWaitForListening()
{
    const QString server = "player:2002";
    auto listening = std::make_unique<DiscSource::Claim>(server, DiscSource::Use::Listening);
    QVERIFY(listening->refusal().isEmpty());

    /* The worker waits for the player, and the player then not for the worker */
    std::atomic<bool> isGranted{false};
    QSemaphore granted;
    QSemaphore done;
    const std::unique_ptr<QThread> worker(QThread::create([&] {
        const DiscSource::Claim work(server);
        isGranted = work.refusal().isEmpty();
        granted.release();
        done.acquire();
    }));
    worker->start();
    QVERIFY(!granted.tryAcquire(1, 50));
    listening.reset();
    QVERIFY(granted.tryAcquire(1, 30000));
    QVERIFY(isGranted);
    QVERIFY(!DiscSource::Claim(server, DiscSource::Use::Listening).refusal().isEmpty());
    done.release();
    QVERIFY(worker->wait(30000));
    QVERIFY(DiscSource::Claim(server, DiscSource::Use::Listening).refusal().isEmpty());
}

void TestDiscSource::remembersNewestFirst()
{
    DiscSource::remember("a:1");
    DiscSource::remember("b:1");
    DiscSource::remember("a:1");
    QCOMPARE(DiscSource::recent(), (QStringList{"a:1", "b:1"}));
    for (int i = 0; i < DiscSource::MAX_RECENT; ++i)
        DiscSource::remember(QString("c%1:1").arg(i));
    QCOMPARE(DiscSource::recent().size(), DiscSource::MAX_RECENT);
    QVERIFY(!DiscSource::recent().contains("a:1"));
}

void TestDiscSource::explainsMissingServer()
{
    AddTaskDialog dialog;
    dialog.addDisc(NO_SERVER);
    auto *list = dialog.findChild<QListWidget *>();
    QTRY_VERIFY_WITH_TIMEOUT(list->item(0)->toolTip().contains('\n'), 30000);
    QVERIFY(!dialog.findChild<QPushButton *>("add")->isEnabled());
    QVERIFY(DiscSource::recent().isEmpty());

    /* The server can have been started since */
    dialog.addDisc(NO_SERVER);
    QCOMPARE(list->count(), 1);
    QVERIFY(!list->item(0)->toolTip().contains('\n'));
    QTRY_VERIFY_WITH_TIMEOUT(list->item(0)->toolTip().contains('\n'), 30000);
}

void TestDiscSource::refusesDiscInUse()
{
    const DiscSource::Claim claim(NO_SERVER);
    QString error;
    QVERIFY(!DiscInfo::read(NO_SERVER, &error).isValid());
    QCOMPARE(error, DiscSource::Claim(NO_SERVER).refusal());

    DsdPipeParameters param = task(*m_dir, writeDisc(*m_dir, "a.iso"), DSD_FORMAT_DSF);
    param.source = NO_SERVER;
    ConvertList list;
    QSignalSpy stopped(&list, &ConvertList::stopped);
    list.addTasks({param});
    list.start();
    QVERIFY(stopped.count() == 1 || stopped.wait(30000));
    list.findChild<QTreeWidget *>()->topLevelItem(0)->setSelected(true);
    QCOMPARE(list.currentTask()->status, ConversionTask::Failed);
    QCOMPARE(list.currentTask()->error, error);
}

void TestDiscSource::deletesDialogAfterReading()
{
    QPointer<AddTaskDialog> dialog = new AddTaskDialog;
    dialog->addDisc(NO_SERVER);
    dialog->deleteWhenRead();
    QTRY_VERIFY_WITH_TIMEOUT(dialog.isNull(), 30000);
}

#ifdef HAVE_RIPPER_DAEMON
/** One connection after the other: reading the disc, and two conversions */
void TestDiscSource::convertsFromServer()
{
    const QString image = writeDisc(*m_dir, "disc.iso");
    ripper_daemon_t daemon;
    start_ripper_daemon(&daemon, image.toUtf8().constData());
    const auto stop = qScopeGuard([&]() { stop_ripper_daemon(&daemon); });
    const QString server = QString::fromLatin1(daemon.address);

    QList<DsdPipeParameters> tasks;
    {
        AddTaskDialog dialog;
        dialog.addDisc(server);
        QTRY_VERIFY(dialog.findChild<QPushButton *>("add")->isEnabled());
        tasks = dialog.parameters();
    }
    QCOMPARE(tasks.size(), 1);
    QCOMPARE(tasks.first().source, server);
    QCOMPARE(tasks.first().disc.title, QString("Test album"));
    QVERIFY(tasks.first().disc.size > 0);
    QCOMPARE(DiscSource::recent(), QStringList{server});

    tasks << tasks.first() << task(*m_dir, image, DSD_FORMAT_DSF, "expected");
    ConvertList list;
    QSignalSpy stopped(&list, &ConvertList::stopped);
    list.addTasks(tasks);
    list.start();
    QVERIFY(stopped.count() == 1 || stopped.wait(60000));
    QCOMPARE(list.countWithStatus(ConversionTask::Finished), 3);
    QCOMPARE(list.damagedCount(), 0);

    const QStringList files = filesIn(m_dir->filePath("out"), "dsf");
    const QStringList expected = filesIn(m_dir->filePath("expected"), "dsf");
    QCOMPARE(files.size(), 4);
    QCOMPARE(expected.size(), 2);
    for (int i = 0; i < files.size(); ++i) {
        QFile file(files.at(i));
        QFile same(expected.at(i % 2));
        QVERIFY(file.open(QIODevice::ReadOnly) && same.open(QIODevice::ReadOnly));
        QVERIFY(file.readAll() == same.readAll());
    }
}
#endif

QTEST_MAIN(TestDiscSource)
#include "test_discsource.moc"
