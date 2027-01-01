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

#include <atomic>

#include "fakeoutput.h"
#include "fixtures.h"
#include "player/channels.h"
#include "player/player.h"

namespace {

QList<PlaylistItem> trackItems(const QString &disc, int count, double seconds,
                               dsdpipe_channel_type_t area = DSDPIPE_CHANNEL_STEREO)
{
    QList<PlaylistItem> items;
    for (int i = 1; i <= count; ++i)
        items << PlaylistItem{disc, area, i, seconds, static_cast<quint32>(seconds * 75)};
    return items;
}

/** Number of samples from start on that do not have the level of the test files */
int wrongSamples(const QByteArray &audio, int start, int end, float level = Fixtures::LEVEL)
{
    const auto *samples = reinterpret_cast<const float *>(audio.constData());
    int wrong = 0;
    for (int i = start; i < end; ++i)
        wrong += (qAbs(samples[i] - level) > 0.02f);
    return wrong;
}

} // namespace

class TestPlayer : public QObject
{
    Q_OBJECT

private slots:
    void tracksWithoutGap();
    void endOfList();
    void seekPauseAndStop();
    void nextAndPrevious();
    void otherFormatInTheList();
    void newListWhilePlaying();
    void multichannel();
    void multichannelOnTwoSpeakers();
    void mixToStereo_data();
    void mixToStereo();
    void sampleRateOfTheDevice();
    void unreadableFile();
    void discThatIsBeingCopied_data();
    void discThatIsBeingCopied();
    void problemsWithTheDevice();
    void dsdWithoutConversion();
    void dsdThatTheDeviceCannotPlay();
    void dsdDeviceStaysOpen();
    void problemsWithTheDsdDevice();
};

/** All samples of these short lists fit in the queue */
#define WAIT_FOR_QUEUE(output, seconds) \
    QTRY_VERIFY((output).isPlaying && (output).queue().queuedSeconds() > (seconds) - 0.001)

/** As a sound device, which reads on until the decoder has told that there is no more */
#define PLAY_TO_END(output) QTRY_VERIFY(((output).play(0.1), (output).queue().audible().ended))

void TestPlayer::tracksWithoutGap()
{
    QTemporaryDir dir;
    Fixtures::Disc disc;
    disc.framesPerTrack = 45;
    FakeOutput output;
    Player player(output);
    player.setItems(trackItems(Fixtures::writeDisc(dir, "disc.iso", disc), 2, 0.6), 0, 0.0);
    player.play();
    WAIT_FOR_QUEUE(output, 1.2);

    const QByteArray audio = output.play(1.2);
    const int samples = static_cast<int>(audio.size() / sizeof(float));
    QCOMPARE(samples, 2 * 57600);
    /* Only the filter at the very start and end of the audio may differ */
    QCOMPARE(wrongSamples(audio, 500, samples - 500), 0);
    QTRY_COMPARE(player.index(), 1);
}

void TestPlayer::endOfList()
{
    QTemporaryDir dir;
    FakeOutput output;
    Player player(output);
    player.setItems(trackItems(Fixtures::writeDisc(dir, "disc.iso"), 2, 1.0), 1, 0.0);
    player.play();
    WAIT_FOR_QUEUE(output, 1.0);

    output.play(1.0);
    PLAY_TO_END(output);
    QTRY_COMPARE(player.state(), Player::State::Stopped);
    QCOMPARE(player.index(), 0);
    QCOMPARE(player.position(), 0.0);
    QVERIFY(!output.isPlaying);
}

void TestPlayer::seekPauseAndStop()
{
    QTemporaryDir dir;
    FakeOutput output;
    Player player(output);
    player.setItems(trackItems(Fixtures::writeDisc(dir, "disc.iso"), 2, 1.0), 0, 0.0);
    player.play();
    WAIT_FOR_QUEUE(output, 2.0);
    output.play(0.25);
    QTRY_COMPARE(player.position(), 0.25);

    player.seek(0.8);
    QCOMPARE(player.position(), 0.8);
    QVERIFY(!output.isPlaying);
    WAIT_FOR_QUEUE(output, 1.2);
    output.play(0.1);
    QTRY_COMPARE(player.position(), 0.9);

    /* A paused player shows the new place and is silent until it goes on there */
    player.pause();
    QVERIFY(!output.isPlaying);
    const int starts = output.starts;
    player.seek(0.2);
    QCOMPARE(player.position(), 0.2);
    QTRY_VERIFY(output.queue().queuedSeconds() > 1.7);
    QCOMPARE(output.starts, starts);
    player.play();
    WAIT_FOR_QUEUE(output, 1.8);
    output.play(0.1);
    QTRY_VERIFY(qAbs(player.position() - 0.3) < 1e-6);

    player.stop();
    QCOMPARE(player.state(), Player::State::Stopped);
    QCOMPARE(player.index(), 0);
    QCOMPARE(player.position(), 0.0);
    QVERIFY(!output.isPlaying);
}

void TestPlayer::nextAndPrevious()
{
    QTemporaryDir dir;
    Fixtures::Disc disc;
    disc.framesPerTrack = 375;
    FakeOutput output;
    Player player(output);
    player.setItems(trackItems(Fixtures::writeDisc(dir, "disc.iso", disc), 2, 5.0), 0, 0.0);
    player.play();
    player.next();
    QCOMPARE(player.index(), 1);
    player.next();
    QCOMPARE(player.index(), 1);

    player.seek(4.0);
    player.previous();
    QCOMPARE(player.index(), 1);
    QCOMPARE(player.position(), 0.0);
    player.previous();
    QCOMPARE(player.index(), 0);
    QCOMPARE(player.state(), Player::State::Playing);
}

/** The output has to start again for another number of channels */
void TestPlayer::otherFormatInTheList()
{
    QTemporaryDir dir;
    FakeOutput output;
    output.device.channels = 6;
    Player player(output);
    const PlaylistItem stereo{Fixtures::writeDsf(dir, "1.dsf", 1.0), DSDPIPE_CHANNEL_STEREO, 1, 1.0, 75};
    const PlaylistItem surround{Fixtures::writeDsf(dir, "2.dsf", 1.0, 2822400, 6),
                                DSDPIPE_CHANNEL_MULTICHANNEL, 1, 1.0, 75};
    player.setItems({stereo, surround, stereo}, 0, 0.0);
    player.play();

    for (const int channels : {2, 6, 2}) {
        WAIT_FOR_QUEUE(output, 1.0);
        QCOMPARE(output.format.channels, channels);
        output.play(1.0);
        PLAY_TO_END(output);
        if (channels == 6)
            QTRY_COMPARE(player.index(), 2);
    }
    QTRY_COMPARE(player.state(), Player::State::Stopped);
    QCOMPARE(output.starts, 3);
}

void TestPlayer::newListWhilePlaying()
{
    QTemporaryDir dir;
    FakeOutput output;
    Player player(output);
    const QString disc = Fixtures::writeDisc(dir, "disc.iso");
    player.setItems(trackItems(disc, 1, 1.0), 0, 0.0);
    player.play();
    WAIT_FOR_QUEUE(output, 1.0);

    player.setItems(trackItems(disc, 2, 1.0), 1, 0.4);
    QCOMPARE(player.state(), Player::State::Playing);
    WAIT_FOR_QUEUE(output, 0.6);
    output.play(0.1);
    QTRY_COMPARE(player.position(), 0.5);
    QCOMPARE(player.index(), 1);
}

void TestPlayer::multichannel()
{
    QTemporaryDir dir;
    Fixtures::Disc disc;
    disc.multichannelTracks = 1;
    FakeOutput output;
    output.device.channels = 6;
    Player player(output);
    player.setItems(trackItems(Fixtures::writeDisc(dir, "disc.iso", disc), 1, 1.0,
                               DSDPIPE_CHANNEL_MULTICHANNEL), 0, 0.0);
    player.play();
    WAIT_FOR_QUEUE(output, 1.0);
    QCOMPARE(output.format.channels, Fixtures::MULTICHANNEL_COUNT);
    QVERIFY(!player.isMixedDown());
}

void TestPlayer::multichannelOnTwoSpeakers()
{
    QTemporaryDir dir;
    Fixtures::Disc disc;
    disc.multichannelTracks = 1;
    FakeOutput output;
    Player player(output);
    player.setItems(trackItems(Fixtures::writeDisc(dir, "disc.iso", disc), 1, 1.0,
                               DSDPIPE_CHANNEL_MULTICHANNEL), 0, 0.0);
    player.play();
    WAIT_FOR_QUEUE(output, 1.0);
    QCOMPARE(output.format.channels, 2);
    QVERIFY(player.isMixedDown());

    /* All channels have the same signal, so the mix has it too */
    const QByteArray audio = output.play(1.0);
    const int samples = static_cast<int>(audio.size() / sizeof(float));
    QCOMPARE(wrongSamples(audio, 500, samples - 500), 0);
}

void TestPlayer::mixToStereo_data()
{
    QTest::addColumn<QList<float>>("in");
    QTest::addColumn<bool>("isLeft");
    QTest::addColumn<bool>("isRight");
    QTest::newRow("mono") << QList<float>{1} << true << true;
    QTest::newRow("left") << QList<float>{1, 0, 0, 0, 0, 0} << true << false;
    QTest::newRow("right") << QList<float>{0, 1, 0, 0, 0, 0} << false << true;
    QTest::newRow("centre") << QList<float>{0, 0, 1, 0, 0, 0} << true << true;
    QTest::newRow("bass effects") << QList<float>{0, 0, 0, 1, 0, 0} << false << false;
    QTest::newRow("left surround") << QList<float>{0, 0, 0, 0, 1, 0} << true << false;
    QTest::newRow("right surround") << QList<float>{0, 0, 0, 0, 0, 1} << false << true;
    QTest::newRow("5.0, left surround") << QList<float>{0, 0, 0, 1, 0} << true << false;
    QTest::newRow("quad, right surround") << QList<float>{0, 0, 0, 1} << false << true;
    QTest::newRow("all") << QList<float>{1, 1, 1, 1, 1, 1} << true << true;
}

void TestPlayer::mixToStereo()
{
    QFETCH(QList<float>, in);
    QFETCH(bool, isLeft);
    QFETCH(bool, isRight);
    float out[2] = {-1.0f, -1.0f};
    Channels::mixToStereo(in.constData(), static_cast<int>(in.size()), 1, out);
    QCOMPARE(out[0] > 0.1f, isLeft);
    QCOMPARE(out[1] > 0.1f, isRight);
    QVERIFY(out[0] >= 0.0f && out[0] < 1.0001f);
    QVERIFY(out[1] >= 0.0f && out[1] < 1.0001f);
}

/** The best rate of the device that the file can be converted to */
void TestPlayer::sampleRateOfTheDevice()
{
    QTemporaryDir dir;
    FakeOutput output;
    output.device.sampleRates = {16000, 96000, 44100};
    Player player(output);
    QSignalSpy failures(&player, &Player::failed);
    const PlaylistItem item{Fixtures::writeDsf(dir, "1.dsf", 1.0), DSDPIPE_CHANNEL_STEREO, 1, 1.0, 75};
    player.setItems({item}, 0, 0.0);
    player.play();
    WAIT_FOR_QUEUE(output, 1.0);
    QCOMPARE(output.format.sampleRate, 96000);

    player.stop();
    output.device.sampleRates = {16000};
    player.play();
    QTRY_COMPARE(failures.size(), 1);
    QCOMPARE(player.state(), Player::State::Stopped);
}

void TestPlayer::unreadableFile()
{
    QTemporaryDir dir;
    FakeOutput output;
    Player player(output);
    QSignalSpy failures(&player, &Player::failed);
    const PlaylistItem good{Fixtures::writeDsf(dir, "1.dsf", 1.0), DSDPIPE_CHANNEL_STEREO, 1, 1.0, 75};
    const PlaylistItem bad{Fixtures::writeGarbage(dir, "2.dsf"), DSDPIPE_CHANNEL_STEREO, 1, 1.0, 75};
    player.setItems({good, bad}, 0, 0.0);
    player.play();
    WAIT_FOR_QUEUE(output, 1.0);
    QCOMPARE(failures.size(), 0);

    /* The good file is played to its end first */
    output.play(1.0);
    PLAY_TO_END(output);
    QTRY_COMPARE(failures.size(), 1);
    QCOMPARE(failures.first().first().toInt(), 1);
    QCOMPARE(player.state(), Player::State::Stopped);
}

void TestPlayer::discThatIsBeingCopied_data()
{
    QTest::addColumn<int>("area");
    QTest::newRow("waits for audio") << int(DSDPIPE_CHANNEL_STEREO);
    QTest::newRow("waits for the contents of the area") << int(DSDPIPE_CHANNEL_MULTICHANNEL);
}

/** A seek and a stop do not wait for what is not copied yet */
void TestPlayer::discThatIsBeingCopied()
{
    QFETCH(int, area);
    QTemporaryDir dir;
    Fixtures::Disc disc;
    disc.multichannelTracks = 2;
    const Fixtures::HeldCopy held(dir, "disc.iso", disc);
    std::atomic<int> owners{0};
    FakeOutput output;
    Player player(output);
    QSignalSpy failures(&player, &Player::failed);

    QList<PlaylistItem> items = trackItems("disc.iso", 2, 1.0);
    for (PlaylistItem &item : items) {
        item.area = static_cast<dsdpipe_channel_type_t>(area);
        item.open = [&held, &owners, type = item.area](dsdpipe_t *pipe, std::shared_ptr<void> &owner) {
            ++owners;
            owner = std::shared_ptr<void>(nullptr, [&owners](void *) { --owners; });
            const int result = dsdpipe_set_source_sacd_input(pipe, held.copy->openInput(),
                                                             held.path.toUtf8().constData(), type);
            return result == DSDPIPE_OK ? QString() : Source::errorText(pipe, result);
        };
    }
    player.setItems(items, 0, 0.0);
    player.play();
    QTRY_COMPARE(owners.load(), 1);
    if (area == DSDPIPE_CHANNEL_STEREO) {
        QTRY_VERIFY(output.queue().queuedSeconds() > 1.5);
        player.seek(0.5);
        QTRY_VERIFY(output.queue().queuedSeconds() > 1.0);
        QCOMPARE(owners.load(), 1);
        player.previous();
        QTRY_VERIFY(output.queue().queuedSeconds() > 1.5);
    }

    /* Everything is closed, in the right order, while the copy still waits */
    player.stop();
    QTRY_COMPARE(owners.load(), 0);
    QCOMPARE(failures.size(), 0);
}

void TestPlayer::problemsWithTheDevice()
{
    QTemporaryDir dir;
    FakeOutput output;
    Player player(output);
    QSignalSpy failures(&player, &Player::failed);
    player.setItems(trackItems(Fixtures::writeDisc(dir, "disc.iso"), 2, 1.0), 0, 0.0);
    player.play();
    WAIT_FOR_QUEUE(output, 1.0);
    output.unplug();
    QCOMPARE(failures.size(), 1);
    QCOMPARE(player.state(), Player::State::Stopped);

    output.device = {};
    player.play();
    QCOMPARE(failures.size(), 2);
    QCOMPARE(player.state(), Player::State::Stopped);
}

/** The bytes of the file, from one track to the next, also when they come from DST */
void TestPlayer::dsdWithoutConversion()
{
    QTemporaryDir dir;
    Fixtures::Disc disc;
    disc.framesPerTrack = 45;
    disc.multichannelTracks = 2;
    const QString path = Fixtures::writeDisc(dir, "disc.iso", disc);
    FakeOutput output;
    output.device.dsd = {{2822400}, {2822400}, QString()};
    Player player(output);
    player.setDsdOutput(Fixtures::dsdOutput("DAC", DsdTransport::Native));

    for (const auto &[area, channels] : {std::pair(DSDPIPE_CHANNEL_STEREO, 2),
                                         std::pair(DSDPIPE_CHANNEL_MULTICHANNEL, 5)}) {
        player.setItems(trackItems(path, 2, 0.6, area), 0, 0.0);
        player.play();
        WAIT_FOR_QUEUE(output, 1.2);
        QCOMPARE(output.format, (StreamFormat{StreamFormat::Type::Dsd, 2822400, channels}));
        QVERIFY(!player.isMixedDown());
        QCOMPARE(output.play(1.2), QByteArray(static_cast<qsizetype>(channels) * 423360, Fixtures::LEVEL_BYTE));
        QTRY_COMPARE(player.index(), 1);
        QTRY_VERIFY(qAbs(player.position() - 0.6) < 1e-6);
        QCOMPARE(output.play(0.1), QByteArray(static_cast<qsizetype>(channels) * 35280, 0x69));
        PLAY_TO_END(output);
        QTRY_COMPARE(player.state(), Player::State::Stopped);
    }
}

/** It is converted, and the next file that fits is not. The DAC has too few bits a second for 6 channels of DSD128. */
void TestPlayer::dsdThatTheDeviceCannotPlay()
{
    QTemporaryDir dir;
    FakeOutput output;
    output.device.dsd = DsdDevice::supportOf([](int rate, int channels) {
        return rate * channels <= 2822400 * 6 && rate <= 5644800;
    });
    Player player(output);
    player.setDsdOutput(Fixtures::dsdOutput("DAC", DsdTransport::Dop));
    const auto item = [&dir](const QString &name, int rate, int channels) {
        return PlaylistItem{Fixtures::writeDsf(dir, name, 1.0, rate, channels),
                            channels > 2 ? DSDPIPE_CHANNEL_MULTICHANNEL : DSDPIPE_CHANNEL_STEREO, 1, 1.0, 75};
    };
    player.setItems({item("1.dsf", 11289600, 2), item("2.dsf", 5644800, 2), item("3.dsf", 5644800, 6),
                     item("4.dsf", 2822400, 6)}, 0, 0.0);
    player.play();
    for (const bool isDsd : {false, true, false, true}) {
        QTRY_VERIFY(output.isPlaying && output.format.isDsd() == isDsd);
        WAIT_FOR_QUEUE(output, 1.0);
        output.play(1.0);
        PLAY_TO_END(output);
    }
    QTRY_COMPARE(player.state(), Player::State::Stopped);
    QCOMPARE(output.starts, 4);
}

void TestPlayer::dsdDeviceStaysOpen()
{
    QTemporaryDir dir;
    FakeOutput output;
    output.device.dsd = {{2822400}, {}, QString()};
    Player player(output);
    player.setDsdOutput(Fixtures::dsdOutput("DAC", DsdTransport::Dop));
    player.setItems(trackItems(Fixtures::writeDisc(dir, "disc.iso"), 2, 1.0), 0, 0.0);
    player.play();
    WAIT_FOR_QUEUE(output, 2.0);

    player.seek(0.5);
    QVERIFY(output.isOpen && !output.isPlaying);
    WAIT_FOR_QUEUE(output, 1.5);
    /* The system loses the device that this output takes, and tells so */
    const int starts = output.starts;
    player.setDevice(QAudioDevice());
    QVERIFY(output.isPlaying);
    QCOMPARE(output.starts, starts);
    player.pause();
    QVERIFY(output.isOpen);
    player.stop();
    QVERIFY(!output.isOpen);
}

void TestPlayer::problemsWithTheDsdDevice()
{
    QTemporaryDir dir;
    FakeOutput output;
    output.device.dsd = {{}, {}, "in use"};
    Player player(output);
    QSignalSpy failures(&player, &Player::failed);
    player.setItems(trackItems(Fixtures::writeDisc(dir, "disc.iso"), 2, 1.0), 0, 0.0);
    player.setDsdOutput(Fixtures::dsdOutput("DAC", DsdTransport::Dop));
    player.play();
    QCOMPARE(failures.size(), 1);
    QCOMPARE(failures.first().last().toString(), QString("in use"));
    QCOMPARE(player.state(), Player::State::Stopped);

    /* A system without another sound device */
    output.device = {{}, 0, {{2822400}, {}, QString()}};
    player.play();
    WAIT_FOR_QUEUE(output, 2.0);
    QVERIFY(output.format.isDsd());
    player.setDsdOutput(DsdOutputInfo());
    QCOMPARE(failures.size(), 2);
}

QTEST_GUILESS_MAIN(TestPlayer)
#include "test_player.moc"
