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

#include "album.h"
#include "albumfolder.h"
#include "discsource.h"
#include "services/formatting.h"

#include <QCoreApplication>
#include <QFileInfo>

#include <algorithm>

namespace {

struct Text {
    Q_DECLARE_TR_FUNCTIONS(Album)
};

/** Tracks as libdsdpipe takes them; empty if there are none */
QString trackSpec(const AreaInfo &area, const QSet<int> &skipped)
{
    if (skipped.isEmpty())
        return QStringLiteral("all");
    QStringList numbers;
    for (const TrackInfo &track : area.tracks) {
        if (!skipped.contains(track.number))
            numbers << QString::number(track.number);
    }
    return numbers.join(QLatin1Char(','));
}

} // namespace

QString Album::name() const
{
    return disc().title.isEmpty() ? DiscSource::name(path()) : disc().title;
}

QString Album::sourceText() const
{
    quint64 size = 0;
    for (const Source &source : sources)
        size += source.disc.size;
    return Text::tr("%1, %2").arg(disc().hybrid ? Text::tr("Hybrid SACD") : disc().sourceName(),
                                  Formatting::size(size));
}

bool Album::isDisc() const
{
    return DiscSource::isDisc(path());
}

QByteArray Album::cover() const
{
    for (const Source &source : sources) {
        if (!source.disc.cover.isEmpty())
            return source.disc.cover;
    }
    return QByteArray();
}

QList<int> Album::areas() const
{
    QList<int> types;
    for (const Source &source : sources) {
        for (const AreaInfo &area : source.disc.areas) {
            if (!types.contains(area.channelType))
                types << area.channelType;
        }
    }
    std::sort(types.begin(), types.end());
    return types;
}

AreaInfo Album::area(int channelType) const
{
    AreaInfo result;
    for (const Source &source : sources) {
        const AreaInfo *area = source.disc.area(channelType);
        if (!area)
            continue;
        if (result.tracks.isEmpty())
            result = *area;
        else
            result.tracks += area->tracks;
    }
    return result;
}

QList<Album::Track> Album::tracks(int channelType) const
{
    QList<Track> result;
    for (int i = 0; i < sources.size(); ++i) {
        const AreaInfo *area = sources.at(i).disc.area(channelType);
        if (!area)
            continue;
        const QSet<int> skipped = sources.at(i).skipped.value(channelType);
        for (const TrackInfo &track : area->tracks)
            result << Track{channelType, i, track, !skipped.contains(track.number)};
    }
    return result;
}

QList<Album::Track> Album::shownTracks() const
{
    QList<Track> result;
    for (const int type : channelTypes)
        result << tracks(type);
    return result;
}

QString Album::titleOf(const Track &track) const
{
    if (!track.info.title.isEmpty())
        return track.info.title;
    const Source &source = sources.at(track.source);
    const bool isFileOfTrack = source.disc.areas.size() == 1
        && source.disc.areas.first().tracks.size() == 1 && !DiscSource::isDisc(source.path);
    return isFileOfTrack ? QFileInfo(source.path).completeBaseName()
                         : Text::tr("Track %1").arg(track.info.number);
}

QList<DsdPipeParameters> Album::tasks(const DsdPipeParameters &settings) const
{
    QList<DsdPipeParameters> result;
    QSet<int> areas;
    for (const Source &source : sources) {
        for (const int type : channelTypes) {
            const AreaInfo *area = source.disc.area(type);
            if (!area)
                continue;
            DsdPipeParameters param = settings;
            param.source = source.path;
            param.copy = copy;
            param.sourceType = source.disc.sourceType;
            param.channelType = type;
            param.disc = source.disc;
            param.trackSpec = trackSpec(*area, source.skipped.value(type));
            if (param.selectedTrackCount() > 0) {
                result << param;
                areas << type;
            }
        }
    }
    if (result.size() > 1) {
        const auto folder = std::make_shared<AlbumFolder>(areas.size() > 1, sources.size() > 1);
        for (DsdPipeParameters &param : result)
            param.albumFolder = folder;
    }
    return result;
}
