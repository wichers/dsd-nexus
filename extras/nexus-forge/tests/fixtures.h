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

#ifndef FIXTURES_H
#define FIXTURES_H

#include <QString>
#include <QStringList>
#include <QTemporaryDir>

#include "gated_input.h"
#include "pipeline/disccopy.h"
#include "pipeline/dsdpipeparameters.h"
#include "player/dsddevice.h"

/** @brief Test files and an empty configuration */
namespace Fixtures {

constexpr int MULTICHANNEL_COUNT = 5;

/** @brief All samples of the files, after the conversion: a constant, so that any gap is noticed */
constexpr float LEVEL = 0.5f;
/** @brief That level in the files: five ones and three zeros are a quarter of full scale, which the
 *         default volume doubles */
constexpr char LEVEL_BYTE = static_cast<char>(0xB5);

/** @brief Contents of a generated SACD image; an area without tracks is left out */
struct Disc {
    QByteArray title = "Test album";
    QByteArray artist = "Test artist";
    int stereoTracks = 2;
    int multichannelTracks = 0;
    unsigned framesPerTrack = 75;   ///< 75 frames are one second
    unsigned pauseFrames = 0;       ///< Before every track
    unsigned dstFrameSize = 0;      ///< Bytes of unreadable DST frames, 0 for DSD
    int number = 1;                 ///< In a set
    int count = 1;                  ///< Discs in the set
    bool loud = false;              ///< The largest signal that DSD can hold, and not LEVEL
};

/** @brief Use settings of the test, not those of the user */
void useSettings(const QTemporaryDir &dir);

/** @brief Write an image; its tracks are named "Track 1" and so on */
QString writeDisc(const QTemporaryDir &dir, const QString &name, const Disc &disc = Disc());

/** @brief Write a DSF file without tags */
QString writeDsf(const QTemporaryDir &dir, const QString &name, double seconds,
                 quint32 sampleRate = 2822400, quint32 channels = 2);

/** @brief Write the stereo tracks of a disc as DSF files with tags, which are returned in their order */
QStringList writeTracks(const QTemporaryDir &dir, const QString &folder, const Disc &disc = Disc());

/** @brief Write a picture that is the cover of the files in the same folder; returns its contents */
QByteArray writeCover(const QTemporaryDir &dir, const QString &folder = QString());

/** @brief A file with the name of a disc image that is not one */
QString writeGarbage(const QTemporaryDir &dir, const QString &name);

/** @brief Task that converts all stereo tracks of an image into a folder of the directory */
DsdPipeParameters task(const QTemporaryDir &dir, const QString &source, uint32_t formats,
                       const QString &outputFolder = QStringLiteral("out"));

/**
 * @brief A copy of a disc whose drive stops before the end of the stereo audio
 *
 * The copy goes on after open() and fails after fail().
 */
class HeldCopy
{
public:
    HeldCopy(const QTemporaryDir &dir, const QString &name, const Disc &contents = Disc());
    /** @brief Tasks with the copy must be gone */
    ~HeldCopy();
    void open() { gate_open(m_gate); }
    void fail() { gate_fail(m_gate); }
    /** @brief As task(), for the image that the copy makes */
    DsdPipeParameters task(const QTemporaryDir &dir, uint32_t formats) const;

    QString path;
    DiscInfo disc;
    std::shared_ptr<DiscCopy> copy;

private:
    iso_image_t m_image;
    gate_t *m_gate;
};

/** @brief Output for DSD that only FakeOutput knows */
DsdOutputInfo dsdOutput(const QString &name, DsdTransport transport);

/** @brief Files below a folder with this extension */
QStringList filesIn(const QString &folder, const QString &extension);

/** @brief Contents of a file; empty if it cannot be read */
QByteArray contentsOf(const QString &path);

} // namespace Fixtures

#endif // FIXTURES_H
