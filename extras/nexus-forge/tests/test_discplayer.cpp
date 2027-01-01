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
#include "pipeline/disclibrary.h"
#include "pipeline/discplayer.h"
#include "pipeline/discsource.h"
#include "player/player.h"

#include <QSignalSpy>
#include <QTest>

using namespace Fixtures;

namespace {

/** Nothing listens there */
const QString NO_SERVER = QStringLiteral("127.0.0.1:1");

/** Nothing of a source is open any more */
void waitUntilClosed(const QString &source)
{
    QTRY_VERIFY(DiscSource::Claim(source, DiscSource::Use::Listening).refusal().isEmpty());
}

} // namespace

class TestDiscPlayer : public QObject
{
    Q_OBJECT
private slots:
    void init()
    {
        m_dir.reset(new QTemporaryDir);
        useSettings(*m_dir);
        m_output.reset(new FakeOutput);
        m_player.reset(new Player(*m_output));
        m_library.reset(new DiscLibrary);
        m_discPlayer.reset(new DiscPlayer(*m_player, *m_library));
    }
    void cleanup()
    {
        m_discPlayer.reset();
        m_player.reset();
        m_library.reset();
    }
    void playsTracksWithPauses();
    void playsOnlyTheAreaOfTheTrack();
    void goesOnInTheOtherArea();
    void playsLooseFiles();
    void followsTrackWhenFilesJoin();
    void stopsWhenTheAlbumIsClosed();
    void playsWhatIsBeingCopied();
    void explainsFailedCopy();
    void refusesDiscInUse();

private:
    QScopedPointer<QTemporaryDir> m_dir;
    QScopedPointer<FakeOutput> m_output;
    QScopedPointer<Player> m_player;
    QScopedPointer<DiscLibrary> m_library;
    QScopedPointer<DiscPlayer> m_discPlayer;

    /** Returns the ID of the album */
    int open(const QString &path)
    {
        QSignalSpy opened(m_library.data(), &DiscLibrary::opened);
        m_library->openPaths({path});
        if (!QTest::qWaitFor([&] { return opened.count() > 0; }))
            return 0;
        const int id = opened.first().first().value<QList<int>>().first();
        const bool isRead = QTest::qWaitFor([&] {
            return !m_library->album(id) || m_library->album(id)->state != Album::Reading;
        });
        return isRead ? id : 0;
    }
};

void TestDiscPlayer::playsTracksWithPauses()
{
    Disc disc;
    disc.stereoTracks = 3;
    disc.pauseFrames = 30;
    const int id = open(writeDisc(*m_dir, "a.iso", disc));
    QSignalSpy changed(m_discPlayer.data(), &DiscPlayer::trackChanged);

    /* A track that is not converted can be heard all the same */
    m_library->chooseTrack(id, 1, false);
    m_discPlayer->play(id, 1);
    QCOMPARE(m_player->state(), Player::State::Playing);
    QCOMPARE(m_discPlayer->albumId(), id);
    QCOMPARE(m_discPlayer->track(), 1);
    QCOMPARE(m_discPlayer->shownTrack(), 1);
    QVERIFY(changed.count() > 0);
    QCOMPARE(m_player->items().size(), 3);
    QCOMPARE(m_player->items().at(1).seconds, 1.4);
    QCOMPARE(m_player->items().at(2).seconds, 1.0);
    QTRY_VERIFY(m_output->isPlaying && m_output->queue().queuedSeconds() > 1.9);

    /* Another track of the same album; ticks change nothing */
    m_discPlayer->play(id, 0);
    QCOMPARE(m_discPlayer->track(), 0);
    m_library->chooseAllTracks(id, false);
    QCOMPARE(m_player->state(), Player::State::Playing);
}

void TestDiscPlayer::playsOnlyTheAreaOfTheTrack()
{
    Disc disc;
    disc.multichannelTracks = 3;
    const int id = open(writeDisc(*m_dir, "a.iso", disc));
    m_library->chooseAreas(id, {DSDPIPE_CHANNEL_STEREO, DSDPIPE_CHANNEL_MULTICHANNEL});

    m_discPlayer->play(id, 3);
    QCOMPARE(m_discPlayer->channelType(), int(DSDPIPE_CHANNEL_MULTICHANNEL));
    QCOMPARE(m_discPlayer->track(), 1);
    QCOMPARE(m_discPlayer->shownTrack(), 3);
    QCOMPARE(m_player->items().size(), 3);

    m_discPlayer->play(id, 0);
    QCOMPARE(m_discPlayer->channelType(), int(DSDPIPE_CHANNEL_STEREO));
    QCOMPARE(m_player->items().size(), 2);
}

void TestDiscPlayer::goesOnInTheOtherArea()
{
    Disc disc;
    disc.multichannelTracks = 1;
    const int id = open(writeDisc(*m_dir, "a.iso", disc));
    m_discPlayer->play(id, 0);
    QTRY_VERIFY(m_output->isPlaying);
    m_player->seek(0.5);
    m_library->chooseAreas(id, {DSDPIPE_CHANNEL_MULTICHANNEL});
    QCOMPARE(m_player->state(), Player::State::Playing);
    QCOMPARE(m_discPlayer->channelType(), int(DSDPIPE_CHANNEL_MULTICHANNEL));
    QCOMPARE(m_player->position(), 0.5);

    /* This area does not have the second track */
    m_library->chooseAreas(id, {DSDPIPE_CHANNEL_STEREO});
    m_discPlayer->play(id, 1);
    m_library->chooseAreas(id, {DSDPIPE_CHANNEL_MULTICHANNEL});
    QCOMPARE(m_discPlayer->track(), 0);

    /* With both, it stays where it is */
    m_library->chooseAreas(id, {DSDPIPE_CHANNEL_STEREO, DSDPIPE_CHANNEL_MULTICHANNEL});
    QCOMPARE(m_discPlayer->channelType(), int(DSDPIPE_CHANNEL_MULTICHANNEL));
    QCOMPARE(m_discPlayer->shownTrack(), 2);
}

void TestDiscPlayer::playsLooseFiles()
{
    const QStringList files = writeTracks(*m_dir, "album");
    QSignalSpy merged(m_library.data(), &DiscLibrary::merged);
    const int id = open(m_dir->filePath("album"));
    QTRY_COMPARE(merged.count(), 1);

    m_discPlayer->play(id, 0);
    QCOMPARE(m_player->items().size(), 2);
    QCOMPARE(m_player->items().at(0).path, files.at(0));
    QCOMPARE(m_player->items().at(1).path, files.at(1));
    QTRY_VERIFY(m_output->isPlaying && m_output->queue().queuedSeconds() > 1.9);
    m_output->play(1.5);
    QTRY_COMPARE(m_discPlayer->track(), 1);
    QCOMPARE(m_output->starts, 1);      /* Without a gap */
}

void TestDiscPlayer::followsTrackWhenFilesJoin()
{
    Disc disc;
    disc.stereoTracks = 3;
    const QStringList files = writeTracks(*m_dir, "album", disc);
    const int id = open(files.at(1));
    m_discPlayer->play(id, 0);
    QTRY_VERIFY(m_output->isPlaying);

    /* One goes before it and one after it */
    QSignalSpy merged(m_library.data(), &DiscLibrary::merged);
    m_library->openPaths(files);
    QTRY_COMPARE(merged.count(), 2);
    QCOMPARE(m_player->state(), Player::State::Playing);
    QCOMPARE(m_discPlayer->track(), 1);
    QCOMPARE(m_discPlayer->shownTrack(), 1);

    m_player->stop();
    QCOMPARE(m_player->items().size(), 3);
    QCOMPARE(m_player->items().at(m_player->index()).path, files.at(1));
    QCOMPARE(m_discPlayer->track(), 1);
}

void TestDiscPlayer::stopsWhenTheAlbumIsClosed()
{
    const int id = open(writeDisc(*m_dir, "a.iso"));
    const int other = open(writeDisc(*m_dir, "b.iso"));
    m_discPlayer->play(id, 0);
    m_library->close({other});
    QCOMPARE(m_player->state(), Player::State::Playing);
    m_library->close({id});
    QCOMPARE(m_player->state(), Player::State::Stopped);
    QCOMPARE(m_discPlayer->albumId(), 0);
    QVERIFY(!m_discPlayer->album());
    QVERIFY(m_player->items().isEmpty());
}

void TestDiscPlayer::playsWhatIsBeingCopied()
{
    HeldCopy held(*m_dir, "copy.iso");
    const int id = open(writeDisc(*m_dir, "drive.iso"));
    m_discPlayer->play(id, 1);
    m_discPlayer->stopUsing(m_library->at(0).path());
    QCOMPARE(m_player->state(), Player::State::Stopped);

    /* The same track, now from the copy, whose file does not have its name yet */
    m_library->useCopy(id, held.path, held.copy);
    QCOMPARE(m_discPlayer->track(), 1);
    QCOMPARE(m_player->items().first().path, held.path);
    m_discPlayer->play(id, 0);
    QTRY_VERIFY(m_output->isPlaying);
    QVERIFY(!QFile::exists(held.path));

    /* The end of the copy is not heard */
    held.open();
    QCOMPARE(held.copy->wait(60000), SACD_COPY_COMPLETE);
    const int starts = m_output->starts;
    m_library->endCopy(id, true);
    QCOMPARE(m_player->state(), Player::State::Playing);
    QCOMPARE(m_output->starts, starts);

    /* Nothing keeps the copy when the player has stopped */
    const std::weak_ptr<DiscCopy> copy = held.copy;
    m_player->stop();
    QTRY_COMPARE(copy.use_count(), 1);
}

void TestDiscPlayer::explainsFailedCopy()
{
    HeldCopy held(*m_dir, "copy.iso");
    const int id = open(writeDisc(*m_dir, "drive.iso"));
    m_library->useCopy(id, held.path, held.copy);
    QSignalSpy failed(m_discPlayer.data(), &DiscPlayer::failed);
    m_discPlayer->play(id, 1);
    held.fail();
    QTRY_COMPARE(failed.count(), 1);
    QVERIFY(failed.first().first().toString().contains(held.copy->failure()));
    m_library->endCopy(id, false);
    m_player->stop();
    QTRY_COMPARE(held.copy.use_count(), 1);
}

void TestDiscPlayer::refusesDiscInUse()
{
    /* An album that was read from a server: its tracks come from an image here */
    HeldCopy held(*m_dir, "copy.iso");
    const int id = open(writeDisc(*m_dir, "a.iso"));
    m_library->useCopy(id, NO_SERVER, held.copy);
    m_library->endCopy(id, true);
    QVERIFY(m_library->at(0).isDisc());

    QSignalSpy failed(m_discPlayer.data(), &DiscPlayer::failed);
    {
        const DiscSource::Claim work(NO_SERVER);
        m_discPlayer->play(id, 0);
        QTRY_COMPARE(failed.count(), 1);
        QVERIFY(failed.first().first().toString().contains(
            DiscSource::Claim(NO_SERVER, DiscSource::Use::Listening).refusal()));
    }
    waitUntilClosed(NO_SERVER);

    /* It is released as well if the server cannot be reached */
    m_discPlayer->play(id, 0);
    QTRY_COMPARE_WITH_TIMEOUT(failed.count(), 2, 30000);
    waitUntilClosed(NO_SERVER);
}

QTEST_MAIN(TestDiscPlayer)
#include "test_discplayer.moc"
