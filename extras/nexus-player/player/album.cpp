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
#include "source.h"

#include <QCoreApplication>
#include <QFileInfo>

namespace {

struct Text {
    Q_DECLARE_TR_FUNCTIONS(Album)
};

/** Metadata that is released at the end of the scope */
struct Metadata {
    Metadata() { dsdpipe_metadata_init(&values); }
    ~Metadata() { dsdpipe_metadata_free(&values); }
    Metadata(const Metadata &) = delete;
    Metadata &operator=(const Metadata &) = delete;

    dsdpipe_metadata_t values;
};

void readAlbumTexts(dsdpipe_t *pipe, Album *album)
{
    Metadata meta;
    if (dsdpipe_get_album_metadata(pipe, &meta.values) != DSDPIPE_OK)
        return;
    album->title = QString::fromUtf8(meta.values.album_title);
    album->artist = QString::fromUtf8(meta.values.album_artist);
    album->label = QString::fromUtf8(meta.values.album_publisher);
    album->year = meta.values.year;
    const dsdpipe_picture_t &picture = meta.values.picture;
    if (picture.size > 0) {
        album->cover = QByteArray(reinterpret_cast<const char *>(picture.data),
                                  static_cast<qsizetype>(picture.size));
    }
}

Track readTrack(dsdpipe_t *pipe, int position, int count, const QString &path)
{
    Track track;
    track.position = position;
    track.number = position;

    Metadata meta;
    if (dsdpipe_get_track_metadata(pipe, static_cast<uint8_t>(position), &meta.values) == DSDPIPE_OK) {
        track.title = QString::fromUtf8(meta.values.track_title);
        track.performer = QString::fromUtf8(meta.values.track_performer);
        track.seconds = meta.values.duration_seconds;
        track.frames = meta.values.duration_frames;
        if (count == 1 && meta.values.track_number > 0)
            track.number = meta.values.track_number;
    }
    if (track.title.isEmpty()) {
        track.title = (count == 1) ? QFileInfo(path).completeBaseName()
                                   : Text::tr("Track %1").arg(position);
    }
    return track;
}

bool readArea(dsdpipe_t *pipe, dsdpipe_channel_type_t type, const QString &path, Area *area,
              QString *error)
{
    dsdpipe_format_t format = {};
    uint8_t count = 0;
    int result = dsdpipe_get_source_format(pipe, &format);
    if (result == DSDPIPE_OK)
        result = dsdpipe_get_track_count(pipe, &count);
    if (result != DSDPIPE_OK) {
        *error = Source::errorText(pipe, result);
        return false;
    }
    if (count == 0) {
        *error = Text::tr("There are no tracks in it.");
        return false;
    }

    area->type = type;
    area->channels = format.channel_count;
    area->sampleRate = static_cast<int>(format.sample_rate);
    area->dst = (format.type == DSDPIPE_FORMAT_DST);
    area->speakers = QString::fromUtf8(dsdpipe_get_speaker_config_string(&format));
    for (int i = 1; i <= count; ++i)
        area->tracks << readTrack(pipe, i, count, path);
    return true;
}

QString sourceName(dsdpipe_source_type_t type)
{
    switch (type) {
    case DSDPIPE_SOURCE_SACD:   return QStringLiteral("SACD");
    case DSDPIPE_SOURCE_DSF:    return QStringLiteral("DSF");
    case DSDPIPE_SOURCE_DSDIFF: return QStringLiteral("DSDIFF");
    default:                    return QString();
    }
}

/** DSD64 is 64 times the rate of a CD; the 48 kHz family has the same names */
QString rateName(int sampleRate)
{
    for (const int base : {44100, 48000}) {
        if (sampleRate > 0 && sampleRate % (64 * base) == 0)
            return QStringLiteral("DSD%1").arg(sampleRate / base);
    }
    return Text::tr("%1 Hz").arg(sampleRate);
}

} // namespace

const Area &Album::area(dsdpipe_channel_type_t type) const
{
    for (const Area &area : areas) {
        if (area.type == type)
            return area;
    }
    return areas.first();
}

bool Album::hasArea(dsdpipe_channel_type_t type) const
{
    return isValid() && area(type).type == type;
}

QString Album::formatText(const Area &area) const
{
    QStringList parts{sourceName(sourceType), rateName(area.sampleRate)};
    if (area.dst)
        parts << QStringLiteral("DST");
    parts << area.speakers;
    return parts.join(QStringLiteral(", "));
}

Album Album::read(const QString &path, QString *error)
{
    Album album;
    album.path = path;

    /* The first area that opens gives the texts of the album. The others are optional. */
    for (const dsdpipe_channel_type_t type : {DSDPIPE_CHANNEL_STEREO, DSDPIPE_CHANNEL_MULTICHANNEL}) {
        QString reason;
        const Source::Pipe pipe = Source::open(path, type, &reason);
        if (pipe) {
            const dsdpipe_source_type_t sourceType = dsdpipe_get_source_type(pipe.get());
            const bool isDisc = (sourceType == DSDPIPE_SOURCE_SACD);
            Area area;
            if (readArea(pipe.get(), type, path, &area, &reason)) {
                if (!isDisc && area.channels > 2)
                    area.type = DSDPIPE_CHANNEL_MULTICHANNEL;
                if (!album.isValid()) {
                    album.sourceType = sourceType;
                    readAlbumTexts(pipe.get(), &album);
                }
                album.areas << area;
            }
            if (!isDisc) {
                *error = reason;
                break;
            }
        }
        if (error->isEmpty())
            *error = reason;
    }

    if (album.isValid())
        error->clear();
    if (album.title.isEmpty())
        album.title = QFileInfo(path).completeBaseName();
    return album;
}
