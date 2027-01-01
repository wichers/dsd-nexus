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
#include <QMediaDevices>
#include <QObject>
#include <QStringList>
#include <QThreadPool>
#include <QUrl>
#include <QVariantMap>

#include "player/album.h"
#include "player/player.h"
#include "trackmodel.h"

class CoverProvider;
class QSettings;

/**
 * @brief What the window shows and can ask for
 *
 * Reads the files, turns them into a playlist and passes on the state of the player.
 * Times are in milliseconds.
 */
class PlayerController : public QObject
{
    Q_OBJECT

    Q_PROPERTY(bool playing READ isPlaying NOTIFY playingChanged)
    Q_PROPERTY(bool active READ isActive NOTIFY playingChanged)
    Q_PROPERTY(qint64 position READ position NOTIFY positionChanged)
    Q_PROPERTY(qint64 duration READ duration NOTIFY trackChanged)
    Q_PROPERTY(qreal volume READ volume WRITE setVolume NOTIFY volumeChanged)
    /** Only audio that is converted to PCM has a volume here */
    Q_PROPERTY(bool volumeFixed READ isVolumeFixed NOTIFY outputChanged)
    Q_PROPERTY(bool loading READ isLoading NOTIFY loadingChanged)
    Q_PROPERTY(bool hasMedia READ hasMedia NOTIFY playlistChanged)

    Q_PROPERTY(QAbstractItemModel *tracks READ tracks CONSTANT)
    Q_PROPERTY(int currentTrack READ currentTrack NOTIFY trackChanged)
    Q_PROPERTY(QString trackText READ trackText NOTIFY trackChanged)
    Q_PROPERTY(bool hasNext READ hasNext NOTIFY trackChanged)
    Q_PROPERTY(int albumCount READ albumCount NOTIFY playlistChanged)
    Q_PROPERTY(QVariantMap album READ album NOTIFY albumChanged)
    Q_PROPERTY(QString output READ output NOTIFY outputChanged)

    Q_PROPERTY(bool hasAreaChoice READ hasAreaChoice NOTIFY playlistChanged)
    Q_PROPERTY(bool multichannel READ isMultichannel WRITE setMultichannel NOTIFY playlistChanged)

    Q_PROPERTY(QStringList audioDevices READ audioDevices NOTIFY audioDevicesChanged)
    Q_PROPERTY(int audioDeviceIndex READ audioDeviceIndex NOTIFY audioDevicesChanged)

    Q_PROPERTY(QStringList dsdOutputs READ dsdOutputs NOTIFY dsdOutputsChanged)
    Q_PROPERTY(int dsdOutputIndex READ dsdOutputIndex NOTIFY dsdOutputsChanged)

    Q_PROPERTY(QStringList nameFilters READ nameFilters CONSTANT)

public:
    /**
     * @param covers Has to live as long as the window, which owns it
     * @param settings Keeps the DSD output for the next start of the program
     */
    PlayerController(Player &player, CoverProvider &covers, QSettings &settings, QObject *parent = nullptr);
    ~PlayerController() override;

    bool isPlaying() const { return m_player.state() == Player::State::Playing; }
    bool isActive() const { return m_player.state() != Player::State::Stopped; }
    qint64 position() const;
    qint64 duration() const;
    qreal volume() const { return m_volume; }
    bool isVolumeFixed() const { return isActive() && m_player.format().isDsd(); }
    bool isLoading() const { return m_isLoading; }
    bool hasMedia() const { return !m_albums.isEmpty(); }
    QAbstractItemModel *tracks() { return &m_tracks; }
    int currentTrack() const { return m_player.index(); }
    /** @brief Number and title of the current track */
    QString trackText() const;
    bool hasNext() const { return m_player.index() + 1 < m_player.items().size(); }
    int albumCount() const { return static_cast<int>(m_albums.size()); }
    QVariantMap album() const { return m_album; }
    QString output() const;
    bool hasAreaChoice() const;
    bool isMultichannel() const { return m_area == DSDPIPE_CHANNEL_MULTICHANNEL; }
    QStringList audioDevices() const;
    /** @brief -1 for the default device */
    int audioDeviceIndex() const;
    QStringList dsdOutputs() const;
    /** @brief -1 if DSD is converted to PCM */
    int dsdOutputIndex() const { return static_cast<int>(m_dsdOutputs.indexOf(m_dsdOutput)); }
    QStringList nameFilters() const;

    void setVolume(qreal volume);
    void setMultichannel(bool multichannel);

public slots:
    /** @brief Play files instead of those in the list; of folders, all files in them */
    void openFiles(const QList<QUrl> &files);
    void play() { m_player.play(); }
    void pause() { m_player.pause(); }
    void stop() { m_player.stop(); }
    void seek(qint64 position);
    void next() { m_player.next(); }
    void previous() { m_player.previous(); }
    void playTrack(int index);
    /** @param index In audioDevices, or -1 for the default device */
    void setAudioDevice(int index);
    /** @brief Look which outputs are there. The system does not tell when they change. */
    void updateDsdOutputs();
    /** @param index In dsdOutputs, or -1 to convert DSD to PCM */
    void setDsdOutput(int index);

signals:
    void playingChanged();
    void positionChanged();
    void trackChanged();
    void volumeChanged();
    void loadingChanged();
    void playlistChanged();
    void albumChanged();
    void outputChanged();
    void audioDevicesChanged();
    void dsdOutputsChanged();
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
    void updateDevices();
    const Area &areaOf(const Album &album) const { return album.area(m_area); }

    Player &m_player;
    CoverProvider &m_covers;
    QSettings &m_settings;
    QMediaDevices m_devices;
    QThreadPool m_reader;           ///< One thread, because files can be on a slow disk
    quint64 m_readNumber = 0;
    bool m_isLoading = false;

    QList<Album> m_albums;
    QList<Entry> m_entries;
    TrackModel m_tracks;
    dsdpipe_channel_type_t m_area = DSDPIPE_CHANNEL_STEREO;
    QVariantMap m_album;
    QByteArray m_cover;
    int m_coverNumber = 0;

    qreal m_volume = 1.0;
    QByteArray m_device;            ///< ID of the chosen one; empty for the default device
    QAudioDevice m_usedDevice;
    QList<DsdOutputInfo> m_dsdOutputs;
    DsdOutputInfo m_dsdOutput;      ///< Chosen one, or null
};

#endif // UI_PLAYERCONTROLLER_H
