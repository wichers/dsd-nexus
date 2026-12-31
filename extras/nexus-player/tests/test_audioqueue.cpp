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

#include "player/audioqueue.h"

namespace {

constexpr int FRAME = 8;            /* Two channels of 4 bytes */

/** A second of audio with a hundred samples */
AudioQueue::Chunk chunk(int item, double seconds, char value)
{
    return {QByteArray(100 * FRAME, value), FRAME, item, seconds, 1.0};
}

} // namespace

class TestAudioQueue : public QObject
{
    Q_OBJECT

private slots:
    void silentUntilPlayed();
    void oldStreamIsRefused();
    void positionFollowsWhatIsAudible();
    void underrun();
    void end();
};

void TestAudioQueue::silentUntilPlayed()
{
    AudioQueue queue;
    queue.restart(1);
    QVERIFY(queue.push(1, chunk(0, 0.0, 'a')));
    QCOMPARE(queue.read(FRAME), QByteArray(FRAME, 0));

    queue.play(1);
    QCOMPARE(queue.read(100 * FRAME), QByteArray(100 * FRAME, 'a'));
}

void TestAudioQueue::oldStreamIsRefused()
{
    AudioQueue queue;
    queue.restart(1);
    QVERIFY(queue.push(1, chunk(0, 0.0, 'a')));
    queue.restart(2);
    QVERIFY(!queue.push(1, chunk(0, 1.0, 'a')));
    QCOMPARE(queue.queuedSeconds(), 0.0);

    /* A late start of the old stream does not start the new one */
    QVERIFY(queue.push(2, chunk(0, 5.0, 'b')));
    queue.play(1);
    QCOMPARE(queue.read(FRAME), QByteArray(FRAME, 0));
}

void TestAudioQueue::positionFollowsWhatIsAudible()
{
    AudioQueue queue;
    const qint64 latency = 50 * FRAME;
    queue.restart(1);
    queue.play(1);
    queue.push(1, chunk(3, 10.0, 'a'));
    queue.push(1, chunk(4, 0.0, 'b'));

    queue.read(25 * FRAME);
    QCOMPARE(queue.audible(latency).item, -1);
    queue.read(50 * FRAME);
    QCOMPARE(queue.audible(latency).item, 3);
    QCOMPARE(queue.audible(latency).seconds, 10.25);
    /* The next item has been read, but the device still plays the first one */
    queue.read(50 * FRAME);
    QCOMPARE(queue.audible(latency).item, 3);
    QCOMPARE(queue.audible(latency).seconds, 10.75);
    queue.read(50 * FRAME);
    QCOMPARE(queue.audible(latency).item, 4);
    QCOMPARE(queue.audible(latency).seconds, 0.25);
}

void TestAudioQueue::underrun()
{
    AudioQueue queue;
    queue.restart(1);
    queue.play(1);
    queue.push(1, chunk(0, 0.0, 'a'));
    queue.read(100 * FRAME);
    /* The position waits, and the samples behind the silence start on a whole sample */
    QCOMPARE(queue.read(10 * FRAME + 3), QByteArray(10 * FRAME + 3, 0));
    QCOMPARE(queue.audible(0).seconds, 1.0);
    QVERIFY(!queue.audible(0).ended);

    queue.push(1, chunk(0, 1.0, 'b'));
    QCOMPARE(queue.read(FRAME), QByteArray(FRAME - 3, 0) + QByteArray(3, 'b'));
}

void TestAudioQueue::end()
{
    AudioQueue queue;
    const qint64 latency = 10 * FRAME;
    queue.restart(1);
    queue.play(1);
    queue.push(1, chunk(0, 0.0, 'a'));
    queue.finish(1);
    queue.read(105 * FRAME);
    QVERIFY(!queue.audible(latency).ended);
    queue.read(5 * FRAME);
    QVERIFY(queue.audible(latency).ended);
}

QTEST_GUILESS_MAIN(TestAudioQueue)
#include "test_audioqueue.moc"
