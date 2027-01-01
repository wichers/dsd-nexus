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

#include "player/channels.h"
#include "player/dsdfeed.h"

namespace {

constexpr int DSD64 = 2822400;
const StreamFormat STEREO{StreamFormat::Type::Dsd, DSD64, 2};

void fill(AudioQueue &queue, const QByteArray &dsd, int channels = 2)
{
    queue.restart(1);
    queue.play(1, STEREO.silence());
    queue.push(1, {dsd, channels, 0, 0.0, 1.0});
}

QByteArray read(DsdFeed &feed, int frames)
{
    QByteArray out(static_cast<qsizetype>(frames) * feed.frameBytes(), 'x');
    feed.read(out.data(), frames);
    return out;
}

QByteArray hex(const char *text)
{
    return QByteArray::fromHex(text);
}

} // namespace

class TestDsdFeed : public QObject
{
    Q_OBJECT

private slots:
    void layouts_data();
    void layouts();
    void dopAsFloat();
    void markersGoOn();
    void separateBuffers();
    void delay();
    void route_data();
    void route();
};

void TestDsdFeed::layouts_data()
{
    QTest::addColumn<DsdLayout>("layout");
    QTest::addColumn<int>("rate");
    QTest::addColumn<QByteArray>("expected");
    /* The left channel is 01 03 05 07 81 83 85 87 and the right one 02 04 06 08 82 84 86 88 */
    QTest::newRow("bytes") << DsdLayout::Bytes << DSD64 / 8
        << hex("0102 0304 0506 0708 8182 8384 8586 8788");
    QTest::newRow("bytes, first bit lowest") << DsdLayout::BytesReversed << DSD64 / 8
        << hex("8040 c020 a060 e010 8141 c121 a161 e111");
    QTest::newRow("16 bits big endian") << DsdLayout::Words16Be << DSD64 / 16
        << hex("0103 0204 0507 0608 8183 8284 8587 8688");
    QTest::newRow("16 bits little endian") << DsdLayout::Words16Le << DSD64 / 16
        << hex("0301 0402 0705 0806 8381 8482 8785 8886");
    QTest::newRow("32 bits big endian") << DsdLayout::Words32Be << DSD64 / 32
        << hex("01030507 02040608 81838587 82848688");
    QTest::newRow("32 bits little endian") << DsdLayout::Words32Le << DSD64 / 32
        << hex("07050301 08060402 87858381 88868482");
    QTest::newRow("DoP, 24 bits") << DsdLayout::Dop24 << 176400
        << hex("030105 040205 0705fa 0806fa 838105 848205 8785fa 8886fa");
    QTest::newRow("DoP, high bits of 32") << DsdLayout::Dop32 << 176400
        << hex("00030105 00040205 000705fa 000806fa 00838105 00848205 008785fa 008886fa");
    QTest::newRow("DoP, low bits of 32") << DsdLayout::Dop24In32 << 176400
        << hex("03010500 04020500 0705faff 0806faff 83810500 84820500 8785faff 8886faff");
}

void TestDsdFeed::layouts()
{
    QFETCH(DsdLayout, layout);
    QFETCH(int, rate);
    QFETCH(QByteArray, expected);
    AudioQueue queue;
    fill(queue, hex("0102 0304 0506 0708 8182 8384 8586 8788"));
    DsdFeed feed(queue, STEREO, layout, {0, 1});
    QCOMPARE(DsdFeed::deviceRate(DSD64, layout), rate);
    QCOMPARE(read(feed, static_cast<int>(expected.size()) / feed.frameBytes()).toHex(), expected.toHex());
}

/** A system that takes floats turns them into the same 24 bits */
void TestDsdFeed::dopAsFloat()
{
    AudioQueue queue;
    fill(queue, hex("0000 0100 ffff ffff 0180 ff00"));
    DsdFeed feed(queue, STEREO, DsdLayout::DopFloat, {0, 1});
    const QByteArray out = read(feed, 3);
    const auto *samples = reinterpret_cast<const float *>(out.constData());
    const QList<int> expected{0x050001, 0x050000, 0xFAFFFF - 0x1000000, 0xFAFFFF - 0x1000000,
                              0x0501FF, 0x058000};
    for (int i = 0; i < expected.size(); ++i)
        QCOMPARE(static_cast<int>(samples[i] * 8388608.0f), expected.at(i));
}

/** Between two reads, in silence and in a pause; otherwise a DAC hears PCM */
void TestDsdFeed::markersGoOn()
{
    AudioQueue queue;
    fill(queue, QByteArray(3 * 4, 'a'));
    DsdFeed feed(queue, STEREO, DsdLayout::Dop24, {0, 1});
    QByteArray out = read(feed, 1);
    feed.setSuspended(true);
    out += read(feed, 3);
    feed.setSuspended(false);
    out += read(feed, 5);
    queue.restart(2);
    out += read(feed, 2);

    QByteArray payload;
    for (int i = 0; i < out.size(); i += 3) {
        QCOMPARE(static_cast<uchar>(out.at(i + 2)), (i / 6) % 2 ? 0xFA : 0x05);
        payload += out.mid(i, 2);
    }
    const QByteArray silence(4, STEREO.silence());
    QCOMPARE(payload, QByteArray(4, 'a') + silence.repeated(3) + QByteArray(8, 'a')
                          + silence.repeated(3) + silence.repeated(2));
}

void TestDsdFeed::separateBuffers()
{
    AudioQueue queue;
    fill(queue, hex("0102 0304 0506 0708"));
    DsdFeed feed(queue, STEREO, DsdLayout::Bytes, {1, -1, 0});
    QByteArray out[3] = {QByteArray(4, 'x'), QByteArray(4, 'x'), QByteArray(4, 'x')};
    uchar *buffers[3];
    for (int i = 0; i < 3; ++i)
        buffers[i] = reinterpret_cast<uchar *>(out[i].data());
    feed.read(buffers, feed.sampleBytes(), 4);
    QCOMPARE(out[0].toHex(), QByteArray("02040608"));
    QCOMPARE(out[1].toHex(), QByteArray("69696969"));
    QCOMPARE(out[2].toHex(), QByteArray("01030507"));
}

/** What the device still has to play is not audible yet */
void TestDsdFeed::delay()
{
    AudioQueue queue;
    fill(queue, QByteArray(2 * 1000, 'a'));
    DsdFeed feed(queue, STEREO, DsdLayout::Dop32, {0, 1});
    read(feed, 400);
    feed.setDelay(150);
    QCOMPARE(queue.audible().seconds, 0.5);
}

void TestDsdFeed::route_data()
{
    using F = QAudioFormat;
    QTest::addColumn<int>("channels");
    QTest::addColumn<QList<Channels::Speaker>>("speakers");
    QTest::addColumn<QList<int>>("expected");
    const QList<Channels::Speaker> alsa{F::FrontLeft, F::FrontRight, F::BackLeft, F::BackRight,
                                        F::FrontCenter, F::LFE};
    QTest::newRow("mono on two") << 1 << Channels::usualSpeakers(2) << QList<int>{0, 0};
    QTest::newRow("mono on six") << 1 << Channels::usualSpeakers(6) << QList<int>{-1, -1, 0, -1, -1, -1};
    QTest::newRow("stereo on eight") << 2 << Channels::usualSpeakers(8)
                                     << QList<int>{0, 1, -1, -1, -1, -1, -1, -1};
    QTest::newRow("5.0 on six") << 5 << Channels::usualSpeakers(6) << QList<int>{0, 1, 2, -1, 3, 4};
    QTest::newRow("5.1 on six") << 6 << Channels::usualSpeakers(6) << QList<int>{0, 1, 2, 3, 4, 5};
    QTest::newRow("5.1 on eight") << 6 << Channels::usualSpeakers(8)
                                  << QList<int>{0, 1, 2, 3, -1, -1, 4, 5};
    QTest::newRow("5.1 in another order") << 6 << alsa << QList<int>{0, 1, 4, 5, 2, 3};
    QTest::newRow("5.0 on two") << 5 << Channels::usualSpeakers(2) << QList<int>{};
}

void TestDsdFeed::route()
{
    QFETCH(int, channels);
    QFETCH(QList<Channels::Speaker>, speakers);
    QFETCH(QList<int>, expected);
    QCOMPARE(Channels::route(channels, speakers), expected);
}

QTEST_GUILESS_MAIN(TestDsdFeed)
#include "test_dsdfeed.moc"
