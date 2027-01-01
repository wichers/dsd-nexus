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
#include "pipeline/discsource.h"
#include "pipeline/session.h"

#ifdef HAVE_RIPPER_DAEMON
extern "C" {
#include "ripper_daemon.h"
}
#endif

#include <libdsdpipe/dsdpipe.h>

#include <QScopeGuard>
#include <QSemaphore>
#include <QSettings>
#include <QSignalSpy>
#include <QTest>
#include <QThread>

#include <atomic>
#include <memory>

using namespace Fixtures;

namespace {
/** Nothing listens there */
const QString NO_SERVER = QStringLiteral("127.0.0.1:1");
}

/** Drives and servers as the source of albums */
class TestDiscSource : public QObject
{
    Q_OBJECT
private slots:
    void init()
    {
        m_dir.reset(new QTemporaryDir);
        useSettings(*m_dir);
    }
    void namesSources();
    void grantsOneUseAtATime();
    void letsWorkWaitForListening();
    void remembersNewestFirst();
    void explainsMissingServer();
    void refusesDiscInUse();
#ifdef HAVE_RIPPER_DAEMON
    void convertsFromServer();
    void copiesFromServer();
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
    DiscLibrary library;
    QSignalSpy needed(&library, &DiscLibrary::sourceNeeded);
    library.openDisc(NO_SERVER);
    QCOMPARE(library.count(), 1);
    QCOMPARE(needed.count(), 1);
    QTRY_COMPARE_WITH_TIMEOUT(library.at(0).state, Album::Unreadable, 30000);
    QVERIFY(!library.at(0).error.isEmpty());
    QVERIFY(DiscSource::recent().isEmpty());

    /* The server can have been started since */
    library.openDisc(NO_SERVER);
    QCOMPARE(library.count(), 1);
    QCOMPARE(library.at(0).state, Album::Reading);
    QTRY_COMPARE_WITH_TIMEOUT(library.at(0).state, Album::Unreadable, 30000);
}

void TestDiscSource::refusesDiscInUse()
{
    const DiscSource::Claim claim(NO_SERVER);
    QString error;
    QVERIFY(!DiscInfo::read(NO_SERVER, &error).isValid());
    QCOMPARE(error, DiscSource::Claim(NO_SERVER).refusal());

    DsdPipeParameters param = task(*m_dir, writeDisc(*m_dir, "a.iso"), DSD_FORMAT_DSF);
    param.source = NO_SERVER;
    ConversionQueue queue;
    QSignalSpy stopped(&queue, &ConversionQueue::stopped);
    queue.add({param});
    queue.start();
    QVERIFY(stopped.count() == 1 || stopped.wait(30000));
    QCOMPARE(queue.at(0).status, ConversionTask::Failed);
    QCOMPARE(queue.at(0).error, error);
}

#ifdef HAVE_RIPPER_DAEMON
/** One connection after the other: reading the disc, listening to it, and two conversions */
void TestDiscSource::convertsFromServer()
{
    const QString image = writeDisc(*m_dir, "disc.iso");
    ripper_daemon_t daemon;
    start_ripper_daemon(&daemon, image.toUtf8().constData());
    const auto stop = qScopeGuard([&]() { stop_ripper_daemon(&daemon); });
    const QString server = QString::fromLatin1(daemon.address);

    FakeOutput output;
    QSettings settings;
    Session session(output, settings);
    session.library.openDisc(server);
    QTRY_COMPARE(session.library.at(0).state, Album::Ready);
    QCOMPARE(DiscSource::recent(), QStringList{server});
    {
        /* A conversion would have the disc now, so it cannot be another one */
        const DiscSource::Claim work(server);
        QVERIFY(work.refusal().isEmpty());
        session.library.openDisc(server);
        QCOMPARE(session.library.at(0).state, Album::Ready);
    }

    DsdPipeParameters format;
    format.outputFormats = DSD_FORMAT_DSF;
    format.outputDir = m_dir->filePath("out");
    QList<DsdPipeParameters> tasks = session.library.at(0).tasks(format);
    QCOMPARE(tasks.size(), 1);
    QCOMPARE(tasks.first().source, server);
    QCOMPARE(tasks.first().disc.title, QString("Test album"));
    QVERIFY(tasks.first().disc.size > 0);

    session.discPlayer.play(session.library.at(0).id, 1);
    QTRY_VERIFY(output.isPlaying);

    /* The conversion gets the disc, and nothing can be heard until it has ended */
    tasks << tasks.first() << task(*m_dir, image, DSD_FORMAT_DSF, "expected");
    QSignalSpy stopped(&session.queue, &ConversionQueue::stopped);
    session.queue.add(tasks);
    session.queue.start();
    QCOMPARE(session.player.state(), Player::State::Stopped);
    QVERIFY(stopped.count() == 1 || stopped.wait(60000));
    QCOMPARE(session.queue.countOf(ConversionTask::Finished), 3);

    const QStringList files = filesIn(m_dir->filePath("out"), "dsf");
    const QStringList expected = filesIn(m_dir->filePath("expected"), "dsf");
    QCOMPARE(files.size(), 4);
    QCOMPARE(expected.size(), 2);
    for (int i = 0; i < files.size(); ++i) {
        QVERIFY(!contentsOf(files.at(i)).isEmpty());
        QVERIFY(contentsOf(files.at(i)) == contentsOf(expected.at(i % 2)));
    }

    session.discPlayer.play(session.library.at(0).id, 0);
    QTRY_VERIFY(output.isPlaying);
}

/** The album is a file after that, and the server is free */
void TestDiscSource::copiesFromServer()
{
    const QString image = writeDisc(*m_dir, "disc.iso");
    const QString isoPath = m_dir->filePath("copy.iso");
    ripper_daemon_t daemon;
    start_ripper_daemon(&daemon, image.toUtf8().constData());
    const auto stop = qScopeGuard([&]() { stop_ripper_daemon(&daemon); });
    const QString server = QString::fromLatin1(daemon.address);

    FakeOutput output;
    QSettings settings;
    Session session(output, settings);
    session.library.openDisc(server);
    QTRY_COMPARE(session.library.at(0).state, Album::Ready);
    const int id = session.library.at(0).id;
    session.discPlayer.play(id, 0);
    QTRY_VERIFY(output.isPlaying);

    session.copyAlbum(id, isoPath);
    QCOMPARE(session.player.state(), Player::State::Stopped);
    QVERIFY(session.isCopied(session.library.at(0)));
    QTRY_VERIFY_WITH_TIMEOUT(!session.copier.isCopying(), 60000);
    QVERIFY(contentsOf(isoPath) == contentsOf(image));
    QCOMPARE(session.library.at(0).path(), isoPath);
    QVERIFY(!session.library.at(0).isDisc());
    QVERIFY(!session.isCopied(session.library.at(0)));
    QVERIFY(DiscSource::Claim(server, DiscSource::Use::Listening).refusal().isEmpty());

    session.discPlayer.play(id, 1);
    QTRY_VERIFY(output.isPlaying);
}
#endif

QTEST_MAIN(TestDiscSource)
#include "test_discsource.moc"
