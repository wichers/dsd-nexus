/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 * Copyright (c) 2020, 2026 Val Doroshchuk <valbok@gmail.com>
 *
 * Based on QtAVPlayer, whose licence is in LICENSE.QtAVPlayer.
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

#ifndef UI_PLAYERCONTROLLER_H
#define UI_PLAYERCONTROLLER_H

#include <QList>
#include <QObject>
#include <QStringList>
#include <QThreadPool>
#include <QUrl>

#include "player/album.h"
#include "player/player.h"
#include "player/sounddevices.h"
#include "trackmodel.h"

/**
 * @brief What the window shows and can ask for
 *
 * Reads the files, turns them into a playlist and passes on the state of the player.
 * Times are in milliseconds.
 */
class PlayerController : public QObject
{
    Q_OBJECT

public:
    /** @brief Texts about the current album; those that are not known are empty */
    struct AlbumDetails {
        QString title;
        QString artist;
        QString published;
        QString format;
        QByteArray cover;           ///< Contents of an image file
    };

    /** @param settings Keeps the DSD output for the next start of the program */
    PlayerController(Player &player, QSettings &settings, QObject *parent = nullptr);
    ~PlayerController() override;

    bool isPlaying() const { return m_player.state() == Player::State::Playing; }
    bool isActive() const { return m_player.state() != Player::State::Stopped; }
    qint64 position() const;
    qint64 duration() const;
    qreal volume() const { return m_volume; }
    /** @brief Only audio that is converted to PCM has a volume here */
    bool isVolumeFixed() const { return isActive() && m_player.format().isDsd(); }
    bool isLoading() const { return m_isLoading; }
    bool hasMedia() const { return !m_albums.isEmpty(); }
    QAbstractItemModel *tracks() { return &m_tracks; }
    int currentTrack() const { return m_player.index(); }
    bool hasNext() const { return m_player.index() + 1 < m_player.items().size(); }
    const AlbumDetails &album() const { return m_album; }
    bool hasAreaChoice() const;
    bool isMultichannel() const { return m_area == DSDPIPE_CHANNEL_MULTICHANNEL; }
    SoundDevices &soundDevices() { return m_soundDevices; }
    QStringList nameFilters() const;

    void setVolume(qreal volume);
    void setMultichannel(bool multichannel);

    /** @brief Play files instead of those in the list; of folders, all files in them */
    void openFiles(const QList<QUrl> &files);
    void play() { m_player.play(); }
    void pause() { m_player.pause(); }
    void stop() { m_player.stop(); }
    void seek(qint64 position);
    void next() { m_player.next(); }
    void previous() { m_player.previous(); }
    void playTrack(int index);

signals:
    void playingChanged();
    void positionChanged();
    void trackChanged();
    void volumeChanged();
    void loadingChanged();
    void playlistChanged();
    void albumChanged();
    void outputChanged();
    void errorOccurred(const QString &message);

private:
    /** Place of an item of the playlist */
    struct Entry {
        int album;
        int track;                  ///< Index in the area
    };

    void setAlbums(const QList<Album> &albums);
    void fillPlaylist(int index, double position);
    void updateAlbum();
    void updateTrackState();
    const Area &areaOf(const Album &album) const { return album.area(m_area); }

    Player &m_player;
    SoundDevices m_soundDevices;
    QThreadPool m_reader;           ///< One thread, because files can be on a slow disk
    quint64 m_readNumber = 0;
    bool m_isLoading = false;

    QList<Album> m_albums;
    QList<Entry> m_entries;
    TrackModel m_tracks;
    dsdpipe_channel_type_t m_area = DSDPIPE_CHANNEL_STEREO;
    AlbumDetails m_album;

    qreal m_volume = 1.0;
};

#endif // UI_PLAYERCONTROLLER_H
