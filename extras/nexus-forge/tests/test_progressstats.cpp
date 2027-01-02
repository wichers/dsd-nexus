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

#include "pipeline/progressstats.h"
#include "services/formatting.h"

#include <libdsdpipe/dsdpipe.h>

#include <QTest>

class TestProgressStats : public QObject
{
    Q_OBJECT
private slots:
    void startsWithoutValues();
    void computesSpeedAndTimeLeft();
    void followsChangingSpeed();
    void sharesTheTime();
    void resets();
    void formatsDurations();

private:
    /** 10 minutes of audio, read with 1000 bytes for each frame */
    static ConversionProgress progressAt(qint64 ms, quint64 frames)
    {
        ConversionProgress progress;
        progress.framesDone = frames;
        progress.framesTotal = 600 * 75;
        progress.frameRate = 75;
        progress.bytesRead = frames * 1000;
        progress.elapsedMs = ms;
        return progress;
    }
};

void TestProgressStats::startsWithoutValues()
{
    ProgressStats stats;
    QCOMPARE(stats.speed(), 0.0);
    QCOMPARE(stats.averageSpeed(), 0.0);
    QVERIFY(stats.secondsLeft() < 0.0);
    QVERIFY(stats.work().isEmpty());

    stats.update(progressAt(0, 0));
    QCOMPARE(stats.speed(), 0.0);
    QVERIFY(stats.secondsLeft() < 0.0);
}

void TestProgressStats::computesSpeedAndTimeLeft()
{
    ProgressStats stats;
    stats.update(progressAt(0, 0));
    stats.update(progressAt(1000, 750));
    QCOMPARE(stats.speed(), 10.0);
    QCOMPARE(stats.averageSpeed(), 10.0);
    QCOMPARE(stats.bytesPerSecond(), 750000.0);
    QCOMPARE(stats.secondsLeft(), (600 * 75 - 750) / 750.0);
}

void TestProgressStats::followsChangingSpeed()
{
    ProgressStats stats;
    for (int second = 0; second <= 60; ++second)
        stats.update(progressAt(second * 1000, quint64(second) * 75));
    /* Ten times faster for much longer than the averaging takes */
    for (int second = 61; second <= 80; ++second)
        stats.update(progressAt(second * 1000, 60 * 75 + quint64(second - 60) * 750));
    QCOMPARE(stats.speed(), 10.0);
    QCOMPARE(stats.averageSpeed(), (60 + 20 * 10) / 80.0);
}

void TestProgressStats::sharesTheTime()
{
    ConversionProgress progress = progressAt(4000, 7500);
    progress.activities = {
        {DSDPIPE_ACTIVITY_SOURCE, 0, 7500, 1000000},
        {DSDPIPE_ACTIVITY_DST_DECODE, 0, 7500, 2000000},
        {DSDPIPE_ACTIVITY_SINK, DSDPIPE_SINK_FLAC, 7500, 1000000},
    };
    ProgressStats stats;
    stats.update(progress);

    const QVector<ProgressStats::Work> work = stats.work();
    QCOMPARE(work.size(), 3);
    QCOMPARE(work.at(0).share, 0.25);
    QCOMPARE(work.at(1).share, 0.5);
    QCOMPARE(work.at(2).share, 0.25);
    QCOMPARE(work.at(0).speed, 0.0); /* waiting has no speed of its own */
    QCOMPARE(work.at(1).speed, 50.0);
    QCOMPARE(work.at(2).speed, 100.0);
    QVERIFY(work.at(1).name != work.at(2).name);

    const QString flac = work.at(2).name;
    progress.activities.last().sinkType = DSDPIPE_SINK_WAVPACK;
    stats.update(progress);
    QVERIFY(stats.work().at(2).name != flac);
}

void TestProgressStats::resets()
{
    ProgressStats stats;
    stats.update(progressAt(0, 0));
    stats.update(progressAt(1000, 750));
    stats.reset();
    QCOMPARE(stats.speed(), 0.0);
    QCOMPARE(stats.progress().framesDone, quint64(0));
}

void TestProgressStats::formatsDurations()
{
    QCOMPARE(Formatting::duration(0.0), QString("0:00"));
    QCOMPARE(Formatting::duration(562.0), QString("9:22"));
    QCOMPARE(Formatting::duration(4512.0), QString("1:15:12"));
}

QTEST_GUILESS_MAIN(TestProgressStats)
#include "test_progressstats.moc"
