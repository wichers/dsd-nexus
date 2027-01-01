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

#include "fixtures.h"
#include "pipeline/dsdworker.h"

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QImage>
#include <QLocale>
#include <QSettings>
#include <QVector>

#include <cstring>

#include <libdsf/dsf.h>

namespace {

size_t levelFrame(void * /*opaque*/, uint32_t /*frame*/, uint8_t *data)
{
    memset(data, Fixtures::LEVEL_BYTE, SACD_FRAME_SIZE_64 * 2);
    return SACD_FRAME_SIZE_64 * 2;
}

/** A DST frame can hold the DSD data as it is, behind a byte that says so */
size_t multichannelFrame(void * /*opaque*/, uint32_t /*frame*/, uint8_t *data)
{
    const size_t size = SACD_FRAME_SIZE_64 * Fixtures::MULTICHANNEL_COUNT;
    data[0] = 0;
    memset(data + 1, Fixtures::LEVEL_BYTE, size);
    return 1 + size;
}

size_t unreadableFrame(void *opaque, uint32_t /*frame*/, uint8_t *data)
{
    const unsigned size = *static_cast<const unsigned *>(opaque);
    memset(data, 0xA5, size);
    return size;
}

size_t loudFrame(void * /*opaque*/, uint32_t /*frame*/, uint8_t *data)
{
    memset(data, 0xFF, SACD_FRAME_SIZE_64 * 2);
    return SACD_FRAME_SIZE_64 * 2;
}

/** Release the result with iso_free() */
iso_image_t buildDisc(const Fixtures::Disc &disc)
{
    const int count = qMax(disc.stereoTracks, disc.multichannelTracks);
    QVector<QByteArray> titles;
    QVector<iso_track_t> tracks;
    for (int i = 0; i < count; ++i)
        titles << "Track " + QByteArray::number(i + 1);
    for (int i = 0; i < count; ++i) {
        iso_track_t track = {};
        track.frames = disc.framesPerTrack;
        track.pause = disc.pauseFrames;
        track.title = titles.at(i).constData();
        track.performer = disc.artist.constData();
        tracks << track;
    }

    unsigned dstFrameSize = disc.dstFrameSize;
    iso_disc_t iso;
    iso_default_disc(&iso, dstFrameSize ? FRAME_FORMAT_DST : FRAME_FORMAT_DSD_3_IN_14);
    iso.album_title = disc.title.constData();
    iso.album_artist = disc.artist.constData();
    iso.disc_number = static_cast<uint16_t>(disc.number);
    iso.disc_count = static_cast<uint16_t>(disc.count);
    iso.stereo.tracks = tracks.constData();
    iso.stereo.track_count = disc.stereoTracks;
    iso.stereo.get_frame = disc.loud ? loudFrame : levelFrame;
    if (dstFrameSize) {
        iso.stereo.get_frame = unreadableFrame;
        iso.stereo.opaque = &dstFrameSize;
    }
    if (disc.multichannelTracks > 0) {
        iso.multichannel = iso.stereo;
        iso.multichannel.format = FRAME_FORMAT_DST;
        iso.multichannel.channels = Fixtures::MULTICHANNEL_COUNT;
        iso.multichannel.track_count = disc.multichannelTracks;
        if (!dstFrameSize)
            iso.multichannel.get_frame = multichannelFrame;
    }
    if (disc.stereoTracks == 0)
        iso.stereo.channels = 0;

    iso_image_t image = {};
    iso_build(&iso, &image);
    return image;
}

} // namespace

void Fixtures::useSettings(const QTemporaryDir &dir)
{
    QCoreApplication::setOrganizationName(QStringLiteral("nexus-forge-tests"));
    QCoreApplication::setApplicationName(QStringLiteral("nexus-forge-tests"));
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir.filePath("settings"));
    QSettings().clear();

    /* Files are sorted as in this language; the C locale of a build server has no such order */
    QLocale::setDefault(QLocale(QLocale::English, QLocale::UnitedStates));
}

QString Fixtures::writeDisc(const QTemporaryDir &dir, const QString &name, const Disc &disc)
{
    const QString path = dir.filePath(name);
    QDir().mkpath(QFileInfo(path).absolutePath());
    iso_image_t image = buildDisc(disc);
    if (!iso_write(&image, path.toUtf8().constData(), 0, 0))
        qFatal("The test disc cannot be written");
    iso_free(&image);
    return path;
}

QString Fixtures::writeDsf(const QTemporaryDir &dir, const QString &name, double seconds,
                           quint32 sampleRate, quint32 channels)
{
    const QString path = dir.filePath(name);
    const QByteArray audio(static_cast<qsizetype>(seconds * sampleRate / 8) * channels, LEVEL_BYTE);
    const uint32_t type = (channels == 1)   ? DSF_CHANNEL_TYPE_MONO
                          : (channels == 6) ? DSF_CHANNEL_TYPE_5_1_CHANNELS
                                            : DSF_CHANNEL_TYPE_STEREO;
    dsf_t *dsf = nullptr;
    size_t written = 0;
    const bool isWritten = dsf_alloc(&dsf) == DSF_SUCCESS
        && dsf_create(dsf, path.toUtf8().constData(), sampleRate, type, channels, 1) == DSF_SUCCESS
        && dsf_write_audio_data(dsf, reinterpret_cast<const uint8_t *>(audio.constData()),
                                static_cast<size_t>(audio.size()), &written) == DSF_SUCCESS
        && dsf_finalize(dsf) == DSF_SUCCESS && dsf_close(dsf) == DSF_SUCCESS;
    if (!isWritten)
        qFatal("The test file cannot be written");
    dsf_free(dsf);
    return path;
}

QStringList Fixtures::writeTracks(const QTemporaryDir &dir, const QString &folder, const Disc &disc)
{
    const QTemporaryDir converted;
    DsdPipeParameters param = task(converted, writeDisc(converted, "disc.iso", disc), DSD_FORMAT_DSF);
    DsdWorker().run(param);

    QDir().mkpath(dir.filePath(folder));
    QStringList result;
    const QStringList files = filesIn(param.outputDir, "dsf");
    for (const QString &file : files) {
        result << dir.filePath(folder + '/' + QFileInfo(file).fileName());
        if (!QFile::copy(file, result.last()))
            qFatal("The test file cannot be written");
    }
    if (result.size() != disc.stereoTracks)
        qFatal("The test files are missing");
    return result;
}

QByteArray Fixtures::writeCover(const QTemporaryDir &dir, const QString &folder)
{
    const QString path = QDir(dir.filePath(folder)).filePath("cover.png");
    QImage image(40, 40, QImage::Format_RGB32);
    image.fill(Qt::darkCyan);
    QDir().mkpath(QFileInfo(path).absolutePath());
    if (!image.save(path))
        qFatal("The test picture cannot be written");
    return contentsOf(path);
}

QByteArray Fixtures::contentsOf(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

QString Fixtures::writeGarbage(const QTemporaryDir &dir, const QString &name)
{
    QFile file(dir.filePath(name));
    if (!file.open(QIODevice::WriteOnly) || file.write(QByteArray(100000, 'x')) != 100000)
        qFatal("The test file cannot be written");
    return file.fileName();
}

DsdPipeParameters Fixtures::task(const QTemporaryDir &dir, const QString &source,
                                 uint32_t formats, const QString &outputFolder)
{
    QString error;
    DsdPipeParameters param;
    param.source = source;
    param.disc = DiscInfo::read(source, &error);
    param.sourceType = param.disc.sourceType;
    param.outputFormats = formats;
    param.outputDir = dir.filePath(outputFolder);
    return param;
}

Fixtures::HeldCopy::HeldCopy(const QTemporaryDir &dir, const QString &name, const Disc &contents)
    : path(dir.filePath(name))
    , m_image(buildDisc(contents))
    , m_gate(gate_create(&m_image, m_image.stereo.audio_end, m_image.stereo.audio_end))
{
    sacd_t *source = gate_open_disc(m_gate);
    disc = DiscInfo::read(source);
    copy = std::make_shared<DiscCopy>(source, path);
}

Fixtures::HeldCopy::~HeldCopy()
{
    copy->cancel();
    gate_open(m_gate); /* the end of the copy waits for its drive */
    copy.reset();
    gate_destroy(m_gate);
    iso_free(&m_image);
}

DsdPipeParameters Fixtures::HeldCopy::task(const QTemporaryDir &dir, uint32_t formats) const
{
    DsdPipeParameters param;
    param.source = path;
    param.copy = copy;
    param.disc = disc;
    param.sourceType = disc.sourceType;
    param.outputFormats = formats;
    param.outputDir = dir.filePath("out");
    return param;
}

QStringList Fixtures::filesIn(const QString &folder, const QString &extension)
{
    QStringList files;
    QDirIterator it(folder, {QStringLiteral("*.") + extension}, QDir::Files,
                    QDirIterator::Subdirectories);
    while (it.hasNext())
        files << it.next();
    files.sort();
    return files;
}

DsdOutputInfo Fixtures::dsdOutput(const QString &name, DsdTransport transport)
{
    static const DsdBackend backend{"fixture", nullptr, nullptr, nullptr};
    return {&backend, name, name, transport};
}
