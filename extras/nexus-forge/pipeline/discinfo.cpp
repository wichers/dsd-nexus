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

#include "discinfo.h"
#include "discsource.h"
#include "services/formatting.h"

#include <libdsdpipe/dsdpipe.h>
#include <libsacd/sacd.h>
extern "C" {
#include <libsautil/mem.h>
}

#include <QCoreApplication>
#include <QFileInfo>
#include <QLocale>

#include <algorithm>
#include <memory>

namespace {

constexpr int TEXT_CHANNEL = 1;
constexpr int SECTOR_SIZE = 2048;
constexpr double FRAMES_PER_SECOND = 75.0;

struct Text {
    Q_DECLARE_TR_FUNCTIONS(DiscInfo)
};

QString dateText(int year, int month, int day)
{
    if (year <= 0)
        return QString();
    QString text = QStringLiteral("%1").arg(year, 4, 10, QLatin1Char('0'));
    if (month > 0) {
        text += QStringLiteral("-%1").arg(month, 2, 10, QLatin1Char('0'));
        if (day > 0)
            text += QStringLiteral("-%1").arg(day, 2, 10, QLatin1Char('0'));
    }
    return text;
}

/** Bytes of uncompressed DSD */
double dsdBytes(const AreaInfo &area)
{
    return area.seconds() * area.sampleRate / 8.0 * area.channels;
}

/** @param name From the libraries, which have this word for a disc that does not tell */
QString speakersOf(const char *name, int channels)
{
    return qstrcmp(name, "Unknown") == 0 ? Text::tr("%1 channels").arg(channels) : QString::fromUtf8(name);
}

/* === SACD === */

QString albumText(sacd_t *reader, album_text_type_t type)
{
    const char *text = nullptr;
    if (sacd_get_album_text(reader, TEXT_CHANNEL, type, &text) != SACD_OK)
        return QString();
    return QString::fromUtf8(text);
}

QString trackText(sacd_t *reader, uint8_t track, track_type_t type)
{
    const char *text = nullptr;
    if (sacd_get_track_text(reader, track, TEXT_CHANNEL, type, &text) != SACD_OK)
        return QString();
    return QString::fromUtf8(text);
}

QString isrcText(sacd_t *reader, uint8_t track)
{
    area_isrc_t isrc;
    if (sacd_get_track_isrc_num(reader, track, &isrc) != SACD_OK)
        return QString();
    /* The fields follow each other without terminators */
    const QByteArray raw = QByteArray(isrc.country_code, sizeof(isrc.country_code))
        + QByteArray(isrc.owner_code, sizeof(isrc.owner_code))
        + QByteArray(isrc.recording_year, sizeof(isrc.recording_year))
        + QByteArray(isrc.designation_code, sizeof(isrc.designation_code));
    const QString text = QString::fromLatin1(raw.constData()).trimmed();
    return text.size() == raw.size() ? text : QString();
}

bool readArea(sacd_t *reader, channel_t type, AreaInfo *area)
{
    uint8_t trackCount = 0;
    uint16_t channels = 0;
    uint32_t rate = 0;
    frame_format_t format;

    if (sacd_select_channel_type(reader, type) != SACD_OK
        || sacd_get_track_count(reader, &trackCount) != SACD_OK
        || sacd_get_area_channel_count(reader, &channels) != SACD_OK
        || sacd_get_area_sample_frequency(reader, &rate) != SACD_OK
        || sacd_get_area_frame_format_enum(reader, &format) != SACD_OK) {
        return false;
    }

    area->channelType = (type == MULTI_CHANNEL) ? DSDPIPE_CHANNEL_MULTICHANNEL
                                                : DSDPIPE_CHANNEL_STEREO;
    area->channels = channels;
    area->speakers = speakersOf(sacd_get_speaker_config_string(reader), channels);
    area->sampleRate = rate;
    area->dst = (format == FRAME_FORMAT_DST);

    quint64 sectors = 0;
    for (int i = 1; i <= trackCount; ++i) {
        const uint8_t number = static_cast<uint8_t>(i);
        uint32_t frames = 0, pause = 0, start = 0, length = 0;
        sacd_get_track_frame_length(reader, number, &frames);
        if (i < trackCount)
            sacd_get_track_pause(reader, static_cast<uint8_t>(i + 1), &pause);
        sacd_get_track_sectors(reader, number, &start, &length);
        sectors += length;

        TrackInfo track;
        track.number = i;
        track.title = trackText(reader, number, TRACK_TYPE_TITLE);
        track.performer = trackText(reader, number, TRACK_TYPE_PERFORMER);
        track.composer = trackText(reader, number, TRACK_TYPE_COMPOSER);
        track.songwriter = trackText(reader, number, TRACK_TYPE_SONGWRITER);
        track.isrc = isrcText(reader, number);
        track.seconds = frames / FRAMES_PER_SECOND;
        track.playFrames = frames + pause;
        track.playSeconds = track.playFrames / FRAMES_PER_SECOND;
        area->tracks.append(track);
    }
    if (area->dst && sectors > 0)
        area->compression = dsdBytes(*area) / (static_cast<double>(sectors) * SECTOR_SIZE);
    return true;
}

/* === Texts from the tags === */

using Pipe = std::unique_ptr<dsdpipe_t, decltype(&dsdpipe_destroy)>;

void setAlbumTexts(DiscInfo *info, const dsdpipe_metadata_t &meta)
{
    info->title = QString::fromUtf8(meta.album_title);
    info->artist = QString::fromUtf8(meta.album_artist);
    info->label = QString::fromUtf8(meta.album_publisher);
    info->copyright = QString::fromUtf8(meta.album_copyright);
    info->genre = QString::fromUtf8(meta.genre);
    info->released = dateText(meta.year, meta.month, meta.day);
    info->discNumber = meta.disc_number;
    info->discTotal = meta.disc_total;
}

QByteArray coverOf(const dsdpipe_metadata_t &meta)
{
    return QByteArray(reinterpret_cast<const char *>(meta.picture.data),
                      static_cast<qsizetype>(meta.picture.size));
}

void setTrackTexts(TrackInfo *track, const dsdpipe_metadata_t &meta)
{
    track->title = QString::fromUtf8(meta.track_title);
    track->performer = QString::fromUtf8(meta.track_performer);
    track->composer = QString::fromUtf8(meta.track_composer);
    track->songwriter = QString::fromUtf8(meta.track_songwriter);
    track->isrc = QString::fromLatin1(meta.isrc);
}

/** Show an image with the cover and the edited tags that a conversion would use */
void applyTags(const QString &path, DiscInfo *info)
{
    const bool isEdited = QFileInfo::exists(path + QStringLiteral(".xml"));
    for (AreaInfo &area : info->areas) {
        const bool isFirst = (&area == &info->areas.first());
        if (!isFirst && !isEdited)
            break;
        Pipe pipe(dsdpipe_create(), &dsdpipe_destroy);
        if (!pipe || dsdpipe_set_source_sacd(pipe.get(), path.toUtf8().constData(),
                static_cast<dsdpipe_channel_type_t>(area.channelType)) != DSDPIPE_OK) {
            continue;
        }

        dsdpipe_metadata_t meta;
        if (isFirst) {
            if (dsdpipe_get_album_metadata(pipe.get(), &meta) == DSDPIPE_OK) {
                info->cover = coverOf(meta);
                if (isEdited)
                    setAlbumTexts(info, meta);
            }
            dsdpipe_metadata_free(&meta);
        }
        for (TrackInfo &track : area.tracks) {
            if (!isEdited)
                break;
            if (dsdpipe_get_track_metadata(pipe.get(), static_cast<uint8_t>(track.number),
                                           &meta) == DSDPIPE_OK) {
                setTrackTexts(&track, meta);
            }
            dsdpipe_metadata_free(&meta);
        }
    }
}

DiscInfo readSacdImage(const QString &path, QString *error)
{
    std::unique_ptr<sacd_t, decltype(&sacd_destroy)> reader(sacd_create(), &sacd_destroy);
    DiscInfo info;
    if (reader && sacd_init(reader.get(), path.toUtf8().constData(), 1, 1) == SACD_OK)
        info = DiscInfo::read(reader.get());
    if (!info.isValid())
        *error = Text::tr("This is not a readable SACD image.");
    else
        applyTags(path, &info);
    return info;
}

/** Read what is in a drive or on a server now */
DiscInfo readDisc(const QString &source, QString *error)
{
    const DiscSource::Claim claim(source);
    *error = claim.refusal();
    if (!error->isEmpty())
        return DiscInfo();
    DiscSource::Reader reader;
    *error = DiscSource::open(source, reader);
    if (!error->isEmpty())
        return DiscInfo();
    const DiscInfo info = DiscInfo::read(reader.get());
    if (!info.isValid())
        *error = Text::tr("The disc has no readable tracks.");
    return info;
}

/* === DSF and DSDIFF === */

DiscInfo readAudioFile(const QString &path, dsdpipe_source_type_t type, QString *error)
{
    Pipe pipe(dsdpipe_create(), &dsdpipe_destroy);
    if (!pipe) {
        *error = Text::tr("Not enough memory.");
        return DiscInfo();
    }

    const QByteArray name = path.toUtf8();
    int result = (type == DSDPIPE_SOURCE_DSF)
                     ? dsdpipe_set_source_dsf(pipe.get(), name.constData())
                     : dsdpipe_set_source_dsdiff(pipe.get(), name.constData());

    DiscInfo info;
    AreaInfo area;
    dsdpipe_format_t format = {};
    uint8_t trackCount = 0;
    if (result == DSDPIPE_OK)
        result = dsdpipe_get_source_format(pipe.get(), &format);
    if (result == DSDPIPE_OK)
        result = dsdpipe_get_track_count(pipe.get(), &trackCount);

    dsdpipe_metadata_t meta;
    dsdpipe_metadata_init(&meta);
    if (result == DSDPIPE_OK)
        result = dsdpipe_get_album_metadata(pipe.get(), &meta);
    if (result != DSDPIPE_OK) {
        dsdpipe_metadata_free(&meta);
        *error = QString::fromUtf8(dsdpipe_get_error_message(pipe.get()));
        if (error->isEmpty())
            *error = QString::fromUtf8(dsdpipe_error_string(static_cast<dsdpipe_error_t>(result)));
        return DiscInfo();
    }

    info.sourceType = type;
    setAlbumTexts(&info, meta);
    info.catalogNumber = QString::fromUtf8(meta.catalog_number);
    info.cover = coverOf(meta);
    dsdpipe_metadata_free(&meta);

    area.channelType = (format.channel_count > 2) ? DSDPIPE_CHANNEL_MULTICHANNEL
                                                  : DSDPIPE_CHANNEL_STEREO;
    area.channels = format.channel_count;
    area.speakers = speakersOf(dsdpipe_get_speaker_config_string(&format), area.channels);
    area.sampleRate = format.sample_rate;
    area.dst = (format.type == DSDPIPE_FORMAT_DST);

    for (int i = 1; i <= trackCount; ++i) {
        TrackInfo track;
        track.number = i;
        if (dsdpipe_get_track_metadata(pipe.get(), static_cast<uint8_t>(i), &meta) == DSDPIPE_OK) {
            setTrackTexts(&track, meta);
            track.seconds = meta.duration_seconds;
        }
        dsdpipe_metadata_free(&meta);
        area.tracks.append(track);
    }
    dsdpipe_set_keep_pauses(pipe.get(), true);
    for (TrackInfo &track : area.tracks) {
        if (dsdpipe_get_track_metadata(pipe.get(), static_cast<uint8_t>(track.number),
                                       &meta) == DSDPIPE_OK) {
            track.playSeconds = meta.duration_seconds;
            track.playFrames = meta.duration_frames;
        }
        dsdpipe_metadata_free(&meta);
    }

    const qint64 fileSize = QFileInfo(path).size();
    if (area.dst && fileSize > 0)
        area.compression = dsdBytes(area) / static_cast<double>(fileSize);
    info.areas.append(area);
    return info;
}

} // namespace

/* === AreaInfo === */

double AreaInfo::seconds() const
{
    double total = 0.0;
    for (const TrackInfo &track : tracks)
        total += track.seconds;
    return total;
}

QString AreaInfo::nameOf(int channelType)
{
    return channelType == DSDPIPE_CHANNEL_MULTICHANNEL ? Text::tr("Multichannel")
                                                       : Text::tr("Stereo");
}

QString AreaInfo::rateName() const
{
    return Formatting::dsdRate(sampleRate);
}

QString AreaInfo::summary() const
{
    QStringList parts;
    parts << Text::tr("%1 ch").arg(channels) << rateName();
    if (dst && compression > 0.0)
        parts << Text::tr("DST %1:1").arg(QLocale().toString(compression, 'f', 1));
    else if (dst)
        parts << QStringLiteral("DST");
    parts << (tracks.size() == 1 ? Text::tr("1 track")
                                 : Text::tr("%1 tracks").arg(tracks.size()))
          << Formatting::duration(seconds());
    return parts.join(QStringLiteral(", "));
}

/* === DiscInfo === */

QString DiscInfo::sourceName() const
{
    switch (sourceType) {
    case DSDPIPE_SOURCE_SACD:   return QStringLiteral("SACD");
    case DSDPIPE_SOURCE_DSF:    return QStringLiteral("DSF");
    case DSDPIPE_SOURCE_DSDIFF: return QStringLiteral("DSDIFF");
    default:                    return QString();
    }
}

const AreaInfo *DiscInfo::area(int channelType) const
{
    for (const AreaInfo &area : areas) {
        if (area.channelType == channelType)
            return &area;
    }
    return nullptr;
}

bool DiscInfo::isSameDisc(const DiscInfo &other) const
{
    const auto areEqualTracks = [](const TrackInfo &a, const TrackInfo &b) {
        return a.seconds == b.seconds && a.title == b.title;
    };
    const auto areEqualAreas = [&](const AreaInfo &a, const AreaInfo &b) {
        return a.channelType == b.channelType
            && std::equal(a.tracks.cbegin(), a.tracks.cend(), b.tracks.cbegin(), b.tracks.cend(),
                          areEqualTracks);
    };
    return size == other.size && title == other.title && catalogNumber == other.catalogNumber
        && std::equal(areas.cbegin(), areas.cend(), other.areas.cbegin(), other.areas.cend(),
                      areEqualAreas);
}

DiscInfo DiscInfo::read(const QString &path, QString *error)
{
    const QString extension = QFileInfo(path).suffix().toLower();
    DiscInfo info;

    if (DiscSource::isDisc(path))
        return readDisc(path, error);
    if (!QFileInfo::exists(path)) {
        *error = Text::tr("The file does not exist.");
        return info;
    }
    if (extension == QLatin1String("iso")) {
        info = readSacdImage(path, error);
    } else if (extension == QLatin1String("dsf")) {
        info = readAudioFile(path, DSDPIPE_SOURCE_DSF, error);
    } else if (extension == QLatin1String("dff") || extension == QLatin1String("dsdiff")) {
        info = readAudioFile(path, DSDPIPE_SOURCE_DSDIFF, error);
    } else {
        *error = Text::tr("This type of file is not supported.");
        return info;
    }

    info.size = static_cast<quint64>(QFileInfo(path).size());
    return info;
}

DiscInfo DiscInfo::read(sacd_s *reader)
{
    DiscInfo info;
    info.sourceType = DSDPIPE_SOURCE_SACD;

    channel_t types[2];
    uint16_t typeCount = 2;
    if (sacd_get_available_channel_types(reader, types, &typeCount) != SACD_OK)
        return info;
    for (uint16_t i = 0; i < typeCount; ++i) {
        AreaInfo area;
        if (!readArea(reader, types[i], &area))
            continue;
        if (area.channelType == DSDPIPE_CHANNEL_STEREO)
            info.areas.prepend(area);
        else
            info.areas.append(area);
    }

    info.title = albumText(reader, ALBUM_TEXT_TYPE_TITLE);
    info.artist = albumText(reader, ALBUM_TEXT_TYPE_ARTIST);
    info.label = albumText(reader, ALBUM_TEXT_TYPE_PUBLISHER);
    info.copyright = albumText(reader, ALBUM_TEXT_TYPE_COPYRIGHT);

    const char *text = nullptr;
    if (sacd_get_album_catalog_num(reader, &text) == SACD_OK)
        info.catalogNumber = QString::fromUtf8(text).trimmed();

    uint8_t genreTable = 0;
    uint16_t genreIndex = 0;
    if (sacd_get_disc_genre(reader, 1, &genreTable, &genreIndex) == SACD_OK)
        info.genre = QString::fromUtf8(sacd_genre_string(genreTable, genreIndex));

    uint16_t year = 0, number = 0;
    uint8_t month = 0, day = 0;
    if (sacd_get_disc_date(reader, &year, &month, &day) == SACD_OK)
        info.released = dateText(year, month, day);
    if (sacd_get_album_disc_count(reader, &number) == SACD_OK)
        info.discTotal = number;
    if (sacd_get_disc_sequence_num(reader, &number) == SACD_OK)
        info.discNumber = number;
    sacd_get_disc_is_hybrid(reader, &info.hybrid);

    if (char *name = sacd_get_album_dir(reader, SACD_PATH_ARTIST_TITLE, TEXT_CHANNEL)) {
        info.fileName = QString::fromUtf8(name);
        sa_free(name);
    }

    uint32_t sectors = 0;
    if (sacd_get_total_sectors(reader, &sectors) == SACD_OK)
        info.size = static_cast<quint64>(sectors) * SECTOR_SIZE;
    return info;
}
