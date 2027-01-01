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

#ifndef PIPELINE_DISCPLAYER_H
#define PIPELINE_DISCPLAYER_H

#include <QObject>

#include <memory>

class DiscCopy;
class DiscLibrary;
class Player;
struct Album;
struct PlaylistItem;

/**
 * @brief Plays the albums of a library
 *
 * The playlist is one area of one album, also if both areas are chosen to be converted. An album
 * goes on in the other area if that is chosen instead while it plays.
 */
class DiscPlayer : public QObject
{
    Q_OBJECT

public:
    DiscPlayer(Player &player, DiscLibrary &library, QObject *parent = nullptr);

    /** @brief Play a track from its start @param index In Album::shownTracks() */
    void play(int albumId, int index);

    int albumId() const { return m_albumId; }       ///< 0 without an album
    const Album *album() const;                     ///< nullptr without an album
    int channelType() const { return m_channelType; }
    int track() const;                              ///< In Album::tracks() of the channel type
    /** @brief The track in Album::shownTracks(), or -1 if the area is not chosen any more */
    int shownTrack() const;

    /** @brief Close a source that is needed for something else, or will change */
    void stopUsing(const QString &source);

signals:
    /** @brief There is another track, album or area */
    void trackChanged();
    void failed(const QString &message);

private:
    void setAlbum(int albumId, int channelType, int track, double position);
    void followLibrary();
    bool isOutdated(const Album &album) const;

    Player &m_player;
    DiscLibrary &m_library;
    int m_albumId = 0;
    int m_channelType = 0;
    QString m_path;                         ///< Of the album when the playlist was made
    std::shared_ptr<DiscCopy> m_copy;
};

#endif // PIPELINE_DISCPLAYER_H
