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

#include "playercontroller.h"
#include "coverprovider.h"
#include "player/source.h"

#include <QCollator>
#include <QDirIterator>
#include <QFileInfo>
#include <QLocale>
#include <QSettings>

#include <algorithm>

namespace {

/** Files, and those in folders, in the order of their names */
QStringList playableFiles(const QStringList &paths)
{
    QStringList patterns;
    for (const QString &extension : Source::extensions())
        patterns << QStringLiteral("*.") + extension;

    QStringList files;
    for (const QString &path : paths) {
        if (!QFileInfo(path).isDir()) {
            files << path;
            continue;
        }
        QDirIterator it(path, patterns, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext())
            files << it.next();
    }

    QCollator collator;
    collator.setNumericMode(true);
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    std::sort(files.begin(), files.end(), collator);
    return files;
}

QString headingOf(const Album &album)
{
    return album.artist.isEmpty() ? album.title
                                  : album.artist + QStringLiteral(" – ") + album.title;
}

qint64 toMs(double seconds)
{
    return qRound64(seconds * 1000.0);
}

/** @return null if none was saved, or one of another system */
DsdOutputInfo savedDsdOutput(const QSettings &settings)
{
    const QString backendName = settings.value(QStringLiteral("dsdOutput/backend")).toString();
    for (const DsdBackend *backend : DsdBackend::all()) {
        if (backendName == QLatin1String(backend->name)) {
            const bool isDop = settings.value(QStringLiteral("dsdOutput/dop")).toBool();
            return {backend, settings.value(QStringLiteral("dsdOutput/id")).toString(),
                    settings.value(QStringLiteral("dsdOutput/name")).toString(),
                    isDop ? DsdTransport::Dop : DsdTransport::Native};
        }
    }
    return {};
}

void saveDsdOutput(QSettings &settings, const DsdOutputInfo &output)
{
    settings.remove(QStringLiteral("dsdOutput"));
    if (output.isNull())
        return;
    settings.setValue(QStringLiteral("dsdOutput/backend"), QLatin1String(output.backend->name));
    settings.setValue(QStringLiteral("dsdOutput/id"), output.id);
    settings.setValue(QStringLiteral("dsdOutput/name"), output.name);
    settings.setValue(QStringLiteral("dsdOutput/dop"), output.transport == DsdTransport::Dop);
}

} // namespace

PlayerController::PlayerController(Player &player, CoverProvider &covers, QSettings &settings, QObject *parent)
    : QObject(parent)
    , m_player(player)
    , m_covers(covers)
    , m_settings(settings)
    , m_usedDevice(QMediaDevices::defaultAudioOutput())
{
    m_reader.setMaxThreadCount(1);

    connect(&m_player, &Player::stateChanged, this, &PlayerController::playingChanged);
    connect(&m_player, &Player::positionChanged, this, &PlayerController::positionChanged);
    connect(&m_player, &Player::formatChanged, this, &PlayerController::outputChanged);
    connect(&m_player, &Player::stateChanged, this, &PlayerController::outputChanged);
    connect(&m_player, &Player::indexChanged, this, [this] {
        updateAlbum();
        emit trackChanged();
    });
    connect(&m_player, &Player::failed, this, [this](int index, const QString &message) {
        const QString name = QFileInfo(m_player.items().at(index).path).fileName();
        emit errorOccurred(QStringLiteral("%1: %2").arg(name, message));
    });
    connect(&m_devices, &QMediaDevices::audioOutputsChanged, this, &PlayerController::updateDevices);

    m_dsdOutput = savedDsdOutput(m_settings);
    if (!m_dsdOutput.isNull()) {
        m_dsdOutputs << m_dsdOutput;
        m_player.setDsdOutput(m_dsdOutput);
    }
}

PlayerController::~PlayerController()
{
    m_reader.waitForDone();
}

/* === Files === */

void PlayerController::openFiles(const QList<QUrl> &files)
{
    QStringList paths;
    for (const QUrl &url : files) {
        if (url.isLocalFile())
            paths << url.toLocalFile();
    }
    if (paths.isEmpty())
        return;

    m_isLoading = true;
    emit loadingChanged();
    m_reader.start([this, paths, number = ++m_readNumber] {
        QList<Album> albums;
        QStringList errors;
        const QStringList names = playableFiles(paths);
        for (const QString &name : names) {
            QString error;
            const Album album = Album::read(name, &error);
            if (album.isValid())
                albums << album;
            else
                errors << QStringLiteral("%1: %2").arg(QFileInfo(name).fileName(), error);
        }
        if (names.isEmpty())
            errors << tr("There are no SACD images, DSF or DSDIFF files in this folder.");

        QMetaObject::invokeMethod(this, [this, albums, errors, number] {
            if (number != m_readNumber)
                return;     /* Other files were opened since */
            m_isLoading = false;
            emit loadingChanged();
            if (!albums.isEmpty())
                setAlbums(albums);
            if (errors.size() == 1)
                emit errorOccurred(errors.first());
            else if (!errors.isEmpty())
                emit errorOccurred(tr("%1 files cannot be played. The first is %2")
                                       .arg(errors.size()).arg(errors.first()));
        });
    });
}

QStringList PlayerController::nameFilters() const
{
    QStringList patterns;
    for (const QString &extension : Source::extensions())
        patterns << QStringLiteral("*.") + extension;
    return {tr("DSD audio (%1)").arg(patterns.join(QLatin1Char(' '))), tr("All files (*)")};
}

void PlayerController::setAlbums(const QList<Album> &albums)
{
    m_player.stop();
    m_albums = albums;
    fillPlaylist(0, 0.0);
    m_player.play();
}

/** Make the playlist of the chosen area */
void PlayerController::fillPlaylist(int index, double position)
{
    QList<PlaylistItem> items;
    QList<TrackModel::Row> rows;
    m_entries.clear();
    for (int i = 0; i < m_albums.size(); ++i) {
        const Album &album = m_albums.at(i);
        const Area &area = areaOf(album);
        for (int j = 0; j < area.tracks.size(); ++j) {
            const Track &track = area.tracks.at(j);
            m_entries << Entry{i, j};
            items << PlaylistItem{album.path, area.type, track.position, track.seconds, track.frames};
            rows << TrackModel::Row{headingOf(album), track.number, track.title, track.performer,
                                    toMs(track.seconds)};
        }
    }
    m_tracks.setRows(rows);
    m_player.setItems(items, qMin(index, static_cast<int>(items.size()) - 1), position);
    updateAlbum();
    emit trackChanged();
    emit playlistChanged();
}

/* === Album details === */

void PlayerController::updateAlbum()
{
    const int index = m_player.index();
    if (index < 0 || index >= m_entries.size())
        return;
    const Album &album = m_albums.at(m_entries.at(index).album);

    /* The files of an album have the same cover */
    if (album.cover != m_cover) {
        m_cover = album.cover;
        m_covers.setCover(m_cover);
        ++m_coverNumber;
    }

    QStringList published;
    if (!album.label.isEmpty())
        published << album.label;
    if (album.year > 0)
        published << QString::number(album.year);

    m_album = {
        {QStringLiteral("title"), album.title},
        {QStringLiteral("artist"), album.artist},
        {QStringLiteral("published"), published.join(QStringLiteral(", "))},
        {QStringLiteral("format"), album.formatText(areaOf(album))},
        {QStringLiteral("cover"), m_cover.isEmpty()
             ? QString() : QStringLiteral("image://cover/%1").arg(m_coverNumber)},
    };
    emit albumChanged();
}

QString PlayerController::trackText() const
{
    const int index = m_player.index();
    if (index < 0 || index >= m_entries.size())
        return QString();
    const Entry &entry = m_entries.at(index);
    const QList<Track> &tracks = areaOf(m_albums.at(entry.album)).tracks;
    return tr("Track %1 of %2: %3").arg(entry.track + 1).arg(tracks.size()).arg(tracks.at(entry.track).title);
}

bool PlayerController::hasAreaChoice() const
{
    return std::any_of(m_albums.begin(), m_albums.end(),
                       [](const Album &album) { return album.areas.size() > 1; });
}

void PlayerController::setMultichannel(bool multichannel)
{
    if (multichannel == isMultichannel())
        return;
    const int index = m_player.index();
    const Entry entry = index >= 0 ? m_entries.at(index) : Entry{0, 0};
    m_area = multichannel ? DSDPIPE_CHANNEL_MULTICHANNEL : DSDPIPE_CHANNEL_STEREO;

    /* Go on with the same track; an area can have fewer tracks than the other one */
    int newIndex = 0;
    for (int i = 0; i < m_albums.size(); ++i) {
        const int count = static_cast<int>(areaOf(m_albums.at(i)).tracks.size());
        if (i == entry.album) {
            const bool hasTrack = entry.track < count;
            newIndex += hasTrack ? entry.track : 0;
            fillPlaylist(newIndex, hasTrack ? m_player.position() : 0.0);
            return;
        }
        newIndex += count;
    }
    emit playlistChanged();
}

/* === Playing === */

qint64 PlayerController::position() const
{
    return toMs(m_player.position());
}

qint64 PlayerController::duration() const
{
    return toMs(m_player.duration());
}

void PlayerController::seek(qint64 position)
{
    m_player.seek(static_cast<double>(position) / 1000.0);
}

void PlayerController::playTrack(int index)
{
    m_player.moveTo(index);
    m_player.play();
}

void PlayerController::setVolume(qreal volume)
{
    volume = qBound(0.0, volume, 1.0);
    if (qFuzzyCompare(volume, m_volume))
        return;
    m_volume = volume;
    m_player.setVolume(volume);
    emit volumeChanged();
}

QString PlayerController::output() const
{
    const StreamFormat &format = m_player.format();
    if (!isActive() || !format.isValid())
        return QString();
    QString rate;
    if (!format.isDsd())
        rate = tr("%1 kHz").arg(QLocale().toString(format.sampleRate / 1000.0, 'g', 5));
    else if (m_dsdOutput.transport == DsdTransport::Dop)
        rate = tr("%1 (DoP)").arg(dsdRateName(format.sampleRate));
    else
        rate = tr("%1 (native)").arg(dsdRateName(format.sampleRate));
    if (m_player.isMixedDown())
        return tr("%1, mixed down to stereo").arg(rate);
    if (format.channels == 2)
        return tr("%1, stereo").arg(rate);
    return tr("%1, %2 channels").arg(rate).arg(format.channels);
}

/* === Sound devices === */

QStringList PlayerController::audioDevices() const
{
    QStringList names;
    for (const QAudioDevice &device : QMediaDevices::audioOutputs())
        names << device.description();
    return names;
}

int PlayerController::audioDeviceIndex() const
{
    const QList<QAudioDevice> devices = QMediaDevices::audioOutputs();
    for (int i = 0; i < devices.size(); ++i) {
        if (devices.at(i).id() == m_device)
            return i;
    }
    return -1;
}

void PlayerController::setAudioDevice(int index)
{
    m_device = QMediaDevices::audioOutputs().value(index).id();
    updateDevices();
}

/** Use the chosen device while it is there, and the default one otherwise */
void PlayerController::updateDevices()
{
    const int index = audioDeviceIndex();
    const QAudioDevice chosen = QMediaDevices::audioOutputs().value(index);
    const QAudioDevice device = chosen.isNull() ? QMediaDevices::defaultAudioOutput() : chosen;
    if (device != m_usedDevice) {
        m_usedDevice = device;
        m_player.setDevice(chosen);
    }
    emit audioDevicesChanged();
}

QStringList PlayerController::dsdOutputs() const
{
    QStringList names;
    for (const DsdOutputInfo &output : m_dsdOutputs) {
        names << (output.transport == DsdTransport::Dop ? tr("%1 – DoP") : tr("%1 – native DSD"))
                     .arg(output.name);
    }
    return names;
}

void PlayerController::updateDsdOutputs()
{
    m_dsdOutputs = m_player.dsdOutputs();
    /* It stays chosen while it is unplugged or switched off */
    if (!m_dsdOutput.isNull() && !m_dsdOutputs.contains(m_dsdOutput))
        m_dsdOutputs << m_dsdOutput;
    emit dsdOutputsChanged();
}

void PlayerController::setDsdOutput(int index)
{
    const DsdOutputInfo output = m_dsdOutputs.value(index);
    if (output == m_dsdOutput)
        return;
    m_dsdOutput = output;
    saveDsdOutput(m_settings, output);
    m_player.setDsdOutput(output);
    emit dsdOutputsChanged();
}
