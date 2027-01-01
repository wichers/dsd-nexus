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
#include "iso_builder.h"

#include <QFile>
#include <QVector>

#include <cstring>

#include <libdsf/dsf.h>

namespace {

size_t dsdFrame(void *opaque, uint32_t /*frame*/, uint8_t *data)
{
    const size_t size = SACD_FRAME_SIZE_64 * static_cast<size_t>(*static_cast<const int *>(opaque));
    memset(data, Fixtures::LEVEL_BYTE, size);
    return size;
}

/** A DST frame can hold the DSD data as it is, behind a byte that says so */
size_t dstFrame(void *opaque, uint32_t frame, uint8_t *data)
{
    data[0] = 0;
    return 1 + dsdFrame(opaque, frame, data + 1);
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
        track.title = titles.at(i).constData();
        track.performer = "Test artist";
        tracks << track;
    }

    int stereoCount = 2;
    int multichannelCount = Fixtures::MULTICHANNEL_COUNT;
    iso_disc_t iso;
    iso_default_disc(&iso, FRAME_FORMAT_DSD_3_IN_14);
    iso.album_title = disc.title.constData();
    iso.album_artist = "Test artist";
    iso.stereo.tracks = tracks.constData();
    iso.stereo.track_count = disc.stereoTracks;
    iso.stereo.get_frame = dsdFrame;
    iso.stereo.opaque = &stereoCount;
    if (disc.multichannelTracks > 0) {
        iso.multichannel = iso.stereo;
        iso.multichannel.format = FRAME_FORMAT_DST;
        iso.multichannel.channels = Fixtures::MULTICHANNEL_COUNT;
        iso.multichannel.track_count = disc.multichannelTracks;
        iso.multichannel.get_frame = dstFrame;
        iso.multichannel.opaque = &multichannelCount;
    }
    if (disc.stereoTracks == 0)
        iso.stereo.channels = 0;

    iso_image_t image = {};
    iso_build(&iso, &image);
    return image;
}

} // namespace

QString Fixtures::writeDisc(const QTemporaryDir &dir, const QString &name, const Disc &disc)
{
    iso_image_t image = buildDisc(disc);
    const QString path = dir.filePath(name);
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

QString Fixtures::writeGarbage(const QTemporaryDir &dir, const QString &name)
{
    QFile file(dir.filePath(name));
    if (!file.open(QIODevice::WriteOnly) || file.write(QByteArray(100000, 'x')) != 100000)
        qFatal("The test file cannot be written");
    return file.fileName();
}

Fixtures::HeldCopy::HeldCopy(const QTemporaryDir &dir, const QString &name, const Disc &contents)
    : m_path(dir.filePath(name).toUtf8())
    , m_image(buildDisc(contents))
    , m_gate(gate_create(&m_image, m_image.stereo.audio_end, m_image.stereo.audio_end))
    , m_copy(sacd_copy_start(gate_open_disc(m_gate), m_path.constData()))
{
    if (!m_copy)
        qFatal("The copy cannot be started");
}

Fixtures::HeldCopy::~HeldCopy()
{
    sacd_copy_cancel(m_copy);
    gate_open(m_gate);      /* The end of the copy waits for its drive */
    sacd_copy_destroy(m_copy);
    gate_destroy(m_gate);
    iso_free(&m_image);
}

QString Fixtures::HeldCopy::connect(dsdpipe_t *pipe, dsdpipe_channel_type_t area) const
{
    const int result = dsdpipe_set_source_sacd_input(pipe, sacd_copy_open_input(m_copy),
                                                     m_path.constData(), area);
    return result == DSDPIPE_OK ? QString() : Source::errorText(pipe, result);
}

DsdOutputInfo Fixtures::dsdOutput(const QString &name, DsdTransport transport)
{
    static const DsdBackend backend{"fixture", nullptr, nullptr, nullptr};
    return {&backend, name, name, transport};
}
