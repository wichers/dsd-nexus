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

#include <QByteArray>
#include <QString>
#include <QTemporaryDir>

#include "gated_input.h"
#include "player/dsddevice.h"
#include "player/source.h"

/** @brief Test files */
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
    int stereoTracks = 2;
    int multichannelTracks = 0;
    unsigned framesPerTrack = 75;   ///< 75 frames are one second
};

/** @brief Write an image; its tracks are named "Track 1" and so on, by "Test artist" */
QString writeDisc(const QTemporaryDir &dir, const QString &name, const Disc &disc = Disc());

/** @brief Write a DSF file without tags */
QString writeDsf(const QTemporaryDir &dir, const QString &name, double seconds,
                 quint32 sampleRate = 2822400, quint32 channels = 2);

/** @brief A file with the name of a disc image that is not one */
QString writeGarbage(const QTemporaryDir &dir, const QString &name);

/** @brief A copy of a disc whose drive waits at the end of the stereo audio, until the copy is destroyed */
class HeldCopy
{
public:
    HeldCopy(const QTemporaryDir &dir, const QString &name, const Disc &contents = Disc());
    /** @brief No pipe may use the copy any more */
    ~HeldCopy();
    /** @brief Set the copy as source of a pipe; returns the reason of a failure */
    QString connect(dsdpipe_t *pipe, dsdpipe_channel_type_t area) const;

private:
    Q_DISABLE_COPY(HeldCopy)

    QByteArray m_path;
    iso_image_t m_image;
    gate_t *m_gate;
    sacd_copy_t *m_copy;
};

/** @brief Output for DSD that only FakeOutput knows */
DsdOutputInfo dsdOutput(const QString &name, DsdTransport transport);

} // namespace Fixtures

#endif // FIXTURES_H
