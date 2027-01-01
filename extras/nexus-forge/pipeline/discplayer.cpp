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

#include "discplayer.h"
#include "disccopy.h"
#include "disclibrary.h"
#include "discsource.h"
#include "player/player.h"

namespace {

/** How to open an album that is not a file; empty for files */
Source::Opener openerOf(const Album &album, int channelType)
{
    const QByteArray path = album.path().toUtf8();
    const auto area = static_cast<dsdpipe_channel_type_t>(channelType);
    const auto finish = [](dsdpipe_t *pipe, int result) {
        if (result == DSDPIPE_OK)
            result = dsdpipe_set_keep_pauses(pipe, true);
        return result == DSDPIPE_OK ? QString() : Source::errorText(pipe, result);
    };

    if (const std::shared_ptr<DiscCopy> copy = album.copy) {
        return [=](dsdpipe_t *pipe, std::shared_ptr<void> &owner) {
            owner = copy;       /* It has to outlive its input */
            const QString failure = copy->failure();
            if (!failure.isEmpty())
                return failure;
            return finish(pipe, dsdpipe_set_source_sacd_input(pipe, copy->openInput(),
                                                              path.constData(), area));
        };
    }
    if (album.isDisc()) {
        return [=, source = album.path()](dsdpipe_t *pipe, std::shared_ptr<void> &owner) {
            const auto claim = std::make_shared<DiscSource::Claim>(source,
                                                                   DiscSource::Use::Listening);
            owner = claim;
            if (!claim->refusal().isEmpty())
                return claim->refusal();
            return finish(pipe, dsdpipe_set_source_sacd(pipe, path.constData(), area));
        };
    }
    return {};
}

QList<PlaylistItem> playlistOf(const Album &album, int channelType)
{
    const Source::Opener open = openerOf(album, channelType);
    QList<PlaylistItem> items;
    const QList<Album::Track> tracks = album.tracks(channelType);
    for (const Album::Track &track : tracks) {
        items << PlaylistItem{album.sources.at(track.source).path,
                              static_cast<dsdpipe_channel_type_t>(channelType), track.info.number,
                              track.info.playSeconds, track.info.playFrames, open};
    }
    return items;
}

} // namespace

DiscPlayer::DiscPlayer(Player &player, DiscLibrary &library, QObject *parent)
    : QObject(parent)
    , m_player(player)
    , m_library(library)
{
    connect(&m_library, &QAbstractItemModel::dataChanged, this, &DiscPlayer::followLibrary);
    connect(&m_library, &QAbstractItemModel::rowsRemoved, this, &DiscPlayer::followLibrary);
    connect(&m_player, &Player::stateChanged, this, &DiscPlayer::followLibrary);
    connect(&m_player, &Player::indexChanged, this, &DiscPlayer::trackChanged);
    connect(&m_player, &Player::failed, this, [this](int, const QString &message) {
        const QString failure = m_copy ? m_copy->failure() : QString();
        const Album *playing = album();
        emit failed(tr("\"%1\" cannot be played: %2")
                        .arg(playing ? playing->name() : m_path, failure.isEmpty() ? message : failure));
    });
}

const Album *DiscPlayer::album() const
{
    return m_library.album(m_albumId);
}

int DiscPlayer::track() const
{
    const Album *playing = album();
    const int index = m_player.index();
    /* The path of a single source can change, but not its tracks */
    if (!playing || index < 0 || playing->sources.size() == 1)
        return index;
    /* Files that were opened later can be before the one that plays */
    const PlaylistItem &item = m_player.items().at(index);
    const QList<Album::Track> tracks = playing->tracks(m_channelType);
    for (int i = 0; i < tracks.size(); ++i) {
        if (playing->sources.at(tracks.at(i).source).path == item.path)
            return i;
    }
    return -1;
}

int DiscPlayer::shownTrack() const
{
    const Album *playing = album();
    if (!playing || track() < 0)
        return -1;
    int first = 0;
    for (const int type : playing->channelTypes) {
        if (type == m_channelType)
            return first + track();
        first += static_cast<int>(playing->tracks(type).size());
    }
    return -1;
}

void DiscPlayer::play(int albumId, int index)
{
    const Album *album = m_library.album(albumId);
    if (!album || album->state != Album::Ready || index >= album->shownTracks().size())
        return;
    const int type = album->shownTracks().at(index).channelType;
    for (const int before : album->channelTypes) {
        if (before == type)
            break;
        index -= static_cast<int>(album->tracks(before).size());
    }

    const bool isSamePlaylist = albumId == m_albumId && type == m_channelType && !isOutdated(*album);
    if (isSamePlaylist)
        m_player.moveTo(index);
    else
        setAlbum(albumId, type, index, 0.0);
    m_player.play();
}

void DiscPlayer::setAlbum(int albumId, int channelType, int track, double position)
{
    const Album *album = m_library.album(albumId);
    m_albumId = album ? albumId : 0;
    m_channelType = channelType;
    m_path = album ? album->path() : QString();
    m_copy = album ? album->copy : nullptr;
    m_player.setItems(album ? playlistOf(*album, channelType) : QList<PlaylistItem>(), track, position);
    emit trackChanged();
}

bool DiscPlayer::isOutdated(const Album &album) const
{
    return album.path() != m_path || album.copy != m_copy
        || album.tracks(m_channelType).size() != m_player.items().size();
}

void DiscPlayer::followLibrary()
{
    if (m_albumId == 0)
        return;
    const Album *playing = album();
    if (!playing || playing->state != Album::Ready) {
        m_player.stop();
        setAlbum(0, 0, -1, 0.0);
        return;
    }

    const bool isOtherArea = !playing->channelTypes.contains(m_channelType);
    const int type = isOtherArea ? playing->channelTypes.first() : m_channelType;
    /* What sounds now goes on as it is, because a new playlist interrupts it */
    const bool needsPlaylist = isOtherArea
        || (m_player.state() == Player::State::Stopped && isOutdated(*playing));
    if (!needsPlaylist)
        return;
    const int now = track();
    const bool hasTrack = now >= 0 && now < playing->tracks(type).size();
    setAlbum(m_albumId, type, hasTrack ? now : 0, hasTrack ? m_player.position() : 0.0);
}

void DiscPlayer::stopUsing(const QString &source)
{
    const Album *playing = album();
    if (playing && playing->path() == source)
        m_player.stop();
}
