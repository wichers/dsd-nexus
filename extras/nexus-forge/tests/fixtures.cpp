/*
 * DSD Nexus - Qt6 frontend for DSD audio conversion
 * Copyright (c) 2026 Alexander Wichers
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "fixtures.h"
#include "services/constants.h"

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QLocale>
#include <QSettings>
#include <QVector>

#include <cstring>

namespace {

size_t dstFrame(void *opaque, uint32_t /*frame*/, uint8_t *data)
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
    iso.stereo.tracks = tracks.constData();
    iso.stereo.track_count = disc.stereoTracks;
    if (dstFrameSize) {
        iso.stereo.get_frame = dstFrame;
        iso.stereo.opaque = &dstFrameSize;
    } else if (disc.loud) {
        iso.stereo.get_frame = loudFrame;
    }
    if (disc.multichannelTracks > 0) {
        iso.multichannel = iso.stereo;
        iso.multichannel.format = FRAME_FORMAT_DST;
        iso.multichannel.channels = Fixtures::MULTICHANNEL_COUNT;
        iso.multichannel.track_count = disc.multichannelTracks;
        if (!dstFrameSize) {
            dstFrameSize = 1000;
            iso.multichannel.get_frame = dstFrame;
            iso.multichannel.opaque = &dstFrameSize;
        }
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

    QFile constants(QStringLiteral(":/other/constants.xml"));
    if (!constants.open(QIODevice::ReadOnly) || !Constants::readFile(constants))
        qFatal("The constants cannot be read");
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
