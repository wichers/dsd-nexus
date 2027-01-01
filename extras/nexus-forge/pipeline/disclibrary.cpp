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

#include "disclibrary.h"
#include "discsource.h"
#include "outputsettings.h"
#include "player/source.h"

#include <QCollator>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>

#include <algorithm>

namespace {

constexpr int THUMBNAIL_SIZE = 96;

/** "Disc 2" before "Disc 10" */
QCollator naturalOrder()
{
    QCollator collator;
    collator.setNumericMode(true);
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    return collator;
}

/** Files as they are, folders replaced by the files inside that can be opened */
QStringList findFiles(const QStringList &paths, const std::atomic<bool> &isCancelled)
{
    QStringList result;
    for (const QString &path : paths) {
        if (!QFileInfo(path).isDir()) {
            result << path;
            continue;
        }
        QStringList found;
        QDirIterator it(path, DiscLibrary::namePatterns(), QDir::Files,
                        QDirIterator::Subdirectories);
        while (!isCancelled && it.hasNext())
            found << it.next();
        std::sort(found.begin(), found.end(), naturalOrder());
        result << found;
    }
    return result;
}

/** A file with one track, which can belong to an album of more files */
bool isLooseTrack(const DiscInfo &disc)
{
    return disc.sourceType != DSDPIPE_SOURCE_SACD && disc.areas.size() == 1
        && disc.areas.first().tracks.size() == 1;
}

QList<int> preferredAreas(const Album &album)
{
    const QList<int> areas = album.areas();
    const int preferred = OutputSettings::preferredArea();
    if (preferred == OutputSettings::BOTH_AREAS)
        return areas;
    return {areas.contains(preferred) ? preferred : areas.first()};
}

} // namespace

DiscLibrary::DiscLibrary(QObject *parent)
    : QAbstractListModel(parent)
{
    m_reader.setMaxThreadCount(1);      /* Files appear in the order in which they are read */
    m_discReader.setMaxThreadCount(1);
}

DiscLibrary::~DiscLibrary()
{
    m_isClosing = true;
    for (QThreadPool *reader : {&m_reader, &m_discReader}) {
        reader->clear();
        reader->waitForDone();
    }
}

QStringList DiscLibrary::namePatterns()
{
    QStringList patterns;
    for (const QString &extension : Source::extensions())
        patterns << QStringLiteral("*.") + extension;
    return patterns;
}

/* === Opening === */

void DiscLibrary::openPaths(const QStringList &paths)
{
    if (paths.isEmpty())
        return;
    m_reader.start([this, paths] {
        const QStringList files = findFiles(paths, m_isClosing);
        QMetaObject::invokeMethod(this, [this, files] {
            QList<int> ids;
            for (const QString &file : files) {
                const int id = add(DiscSource::isDisc(file) ? file
                                                            : QFileInfo(file).absoluteFilePath());
                if (!ids.contains(id))
                    ids << id;
            }
            emit opened(ids);
        });
    });
}

void DiscLibrary::openDisc(const QString &source)
{
    const auto album = std::find_if(m_albums.cbegin(), m_albums.cend(),
                                    [&](const Album &each) { return each.path() == source; });
    int id = 0;
    if (album == m_albums.cend()) {
        id = add(source);
    } else {
        id = album->id;
        /* Another disc can be in it since the last time, but not while this one is used */
        if (!DiscSource::isAtWork(source))
            readAgain(id);
    }
    emit opened({id});
}

/** Returns the album that has the file */
int DiscLibrary::add(const QString &path)
{
    for (const Album &album : std::as_const(m_albums)) {
        const bool hasPath = std::any_of(album.sources.cbegin(), album.sources.cend(),
                                         [&](const Album::Source &each) { return each.path == path; });
        if (!hasPath)
            continue;
        const int id = album.id;
        if (album.state == Album::Unreadable)
            readAgain(id);
        return id;
    }

    Album album;
    album.id = ++m_lastId;
    album.sources << Album::Source{path, {}, {}};
    beginInsertRows({}, count(), count());
    m_albums << album;
    endInsertRows();
    read(album.id);
    return album.id;
}

void DiscLibrary::readAgain(int id)
{
    Album *album = find(id);
    if (!album || album->copy)
        return;
    Album fresh;
    fresh.id = id;
    fresh.sources << Album::Source{album->path(), {}, {}};
    *album = fresh;
    notify(id);
    read(id);
}

void DiscLibrary::fileChanged(const QString &path)
{
    QList<int> changed;
    for (const Album &album : std::as_const(m_albums)) {
        if (album.path() == path)
            changed << album.id;
    }
    for (const int id : std::as_const(changed))
        readAgain(id);
}

void DiscLibrary::read(int id)
{
    const QString path = album(id)->path();
    const bool isDisc = DiscSource::isDisc(path);
    if (isDisc)
        emit sourceNeeded(path);

    QThreadPool &reader = isDisc ? m_discReader : m_reader;
    reader.start([this, id, path] {
        Result result;
        result.disc = DiscInfo::read(path, &result.error);
        const QImage cover = QImage::fromData(result.disc.cover);
        if (!cover.isNull()) {
            result.thumbnail = cover.scaled(THUMBNAIL_SIZE, THUMBNAIL_SIZE, Qt::KeepAspectRatio,
                                            Qt::SmoothTransformation);
        }
        QMetaObject::invokeMethod(this, [this, id, result] { setResult(id, result); });
    });
}

void DiscLibrary::setResult(int id, const Result &result)
{
    Album *album = find(id);
    if (!album)
        return;     /* Closed since */
    album->sources.first().disc = result.disc;
    album->thumbnail = result.thumbnail;
    album->error = result.error;
    album->state = result.disc.isValid() ? Album::Ready : Album::Unreadable;
    if (album->state == Album::Ready) {
        album->channelTypes = preferredAreas(*album);
        if (album->isDisc())
            DiscSource::remember(album->path());
        if (mergeIntoAlbum(rowOf(id)))
            return;
    }
    notify(id);
}

/** Make the loose files of an album one album; they have the same folder, type and title */
bool DiscLibrary::mergeIntoAlbum(int row)
{
    const Album track = m_albums.at(row);
    if (!isLooseTrack(track.disc()) || track.disc().title.isEmpty())
        return false;
    const QString folder = QFileInfo(track.path()).absolutePath();
    const auto album = std::find_if(m_albums.begin(), m_albums.end(), [&](const Album &each) {
        return each.id != track.id && each.state == Album::Ready && isLooseTrack(each.disc())
            && each.disc().title == track.disc().title
            && each.disc().sourceType == track.disc().sourceType
            && QFileInfo(each.path()).absolutePath() == folder;
    });
    if (album == m_albums.end())
        return false;

    const int id = album->id;
    const auto place = std::upper_bound(
        album->sources.begin(), album->sources.end(), track.sources.first(),
        [order = naturalOrder()](const Album::Source &a, const Album::Source &b) {
            return order.compare(a.path, b.path) < 0;
        });
    album->sources.insert(place, track.sources.first());
    if (!album->channelTypes.contains(track.channelTypes.first()))
        album->channelTypes = preferredAreas(*album);
    if (album->thumbnail.isNull())
        album->thumbnail = track.thumbnail;

    emit merged(track.id, id);
    beginRemoveRows({}, row, row);
    m_albums.removeAt(row);
    endRemoveRows();
    notify(id);
    return true;
}

void DiscLibrary::close(const QList<int> &ids)
{
    for (const int id : ids) {
        const int row = rowOf(id);
        if (row < 0)
            continue;
        beginRemoveRows({}, row, row);
        m_albums.removeAt(row);
        endRemoveRows();
        m_copiedDiscs.remove(id);
    }
}

/* === Albums === */

int DiscLibrary::rowOf(int id) const
{
    for (int row = 0; row < count(); ++row) {
        if (m_albums.at(row).id == id)
            return row;
    }
    return -1;
}

bool DiscLibrary::isReading() const
{
    return std::any_of(m_albums.cbegin(), m_albums.cend(),
                       [](const Album &each) { return each.state == Album::Reading; });
}

const Album *DiscLibrary::album(int id) const
{
    const int row = rowOf(id);
    return row >= 0 ? &m_albums.at(row) : nullptr;
}

Album *DiscLibrary::find(int id)
{
    const int row = rowOf(id);
    return row >= 0 ? &m_albums[row] : nullptr;
}

void DiscLibrary::notify(int id)
{
    const QModelIndex changed = index(rowOf(id));
    emit dataChanged(changed, changed);
}

int DiscLibrary::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : count();
}

QVariant DiscLibrary::data(const QModelIndex &index, int role) const
{
    if (!index.isValid())
        return QVariant();
    const Album &album = m_albums.at(index.row());
    switch (role) {
    case Qt::DisplayRole:
        return album.name();
    case Qt::ToolTipRole: {
        const QString path = QDir::toNativeSeparators(
            album.sources.size() > 1 ? QFileInfo(album.path()).absolutePath() : album.path());
        return album.error.isEmpty() ? path : path + QLatin1Char('\n') + album.error;
    }
    default:
        return QVariant();
    }
}

/* === Choices === */

void DiscLibrary::chooseAreas(int id, const QList<int> &channelTypes)
{
    Album *album = find(id);
    if (!album || album->channelTypes == channelTypes)
        return;
    album->channelTypes = channelTypes;
    notify(id);
}

void DiscLibrary::chooseTrack(int id, int index, bool isChosen)
{
    Album *album = find(id);
    if (!album)
        return;
    const Album::Track track = album->shownTracks().at(index);
    QSet<int> &skipped = album->sources[track.source].skipped[track.channelType];
    if (isChosen)
        skipped.remove(track.info.number);
    else
        skipped.insert(track.info.number);
    notify(id);
}

void DiscLibrary::chooseAllTracks(int id, bool isChosen)
{
    Album *album = find(id);
    if (!album)
        return;
    const QList<Album::Track> tracks = album->shownTracks();
    for (const Album::Track &track : tracks) {
        QSet<int> &skipped = album->sources[track.source].skipped[track.channelType];
        if (isChosen)
            skipped.remove(track.info.number);
        else
            skipped.insert(track.info.number);
    }
    notify(id);
}

/* === Copies === */

void DiscLibrary::useCopy(int id, const QString &isoPath, const std::shared_ptr<DiscCopy> &copy)
{
    Album *album = find(id);
    if (!album)
        return;
    /* An image that is open and will be replaced is not what was read any more */
    QList<int> replaced;
    for (const Album &each : std::as_const(m_albums)) {
        if (each.id != id && each.path() == isoPath)
            replaced << each.id;
    }
    m_copiedDiscs.insert(id, album->path());
    album->sources.first().path = isoPath;
    album->copy = copy;
    notify(id);
    close(replaced);
}

void DiscLibrary::endCopy(int id, bool isComplete)
{
    const QString source = m_copiedDiscs.take(id);
    Album *album = find(id);
    if (!album || source.isEmpty())
        return;
    if (!isComplete)
        album->sources.first().path = source;
    album->copy.reset();
    notify(id);
}
