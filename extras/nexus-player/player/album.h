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

#ifndef PLAYER_ALBUM_H
#define PLAYER_ALBUM_H

#include <QByteArray>
#include <QList>
#include <QString>

#include <libdsdpipe/dsdpipe.h>

struct Track {
    int position = 0;               ///< In the file, from 1
    int number = 0;                 ///< To show; a file with one track can be any track of its album
    QString title;                  ///< Never empty
    QString performer;
    double seconds = 0.0;           ///< With the pause behind it
    quint32 frames = 0;             ///< Whole frames of 1/75 second
};

struct Area {
    dsdpipe_channel_type_t type = DSDPIPE_CHANNEL_STEREO;
    int channels = 0;
    int sampleRate = 0;
    bool dst = false;
    QString speakers;
    QList<Track> tracks;
};

/** @brief What is in a file; a disc can have an area for stereo and one for multichannel */
struct Album {
    QString path;
    dsdpipe_source_type_t sourceType = DSDPIPE_SOURCE_NONE;
    QString title;                  ///< Never empty
    QString artist;
    QString label;
    int year = 0;                   ///< 0 if unknown
    QByteArray cover;               ///< Contents of an image file, or empty
    QList<Area> areas;

    bool isValid() const { return !areas.isEmpty(); }

    /** @brief The area of this type, or else the only one */
    const Area &area(dsdpipe_channel_type_t type) const;
    bool hasArea(dsdpipe_channel_type_t type) const;

    /** @brief Format of an area in words, such as "SACD, DSD64, DST, 5.1" */
    QString formatText(const Area &area) const;

    /**
     * @brief Read a file; the result is not valid on failure
     * @param error Receives the reason of a failure
     */
    static Album read(const QString &path, QString *error);
};

/** @brief Usual name such as DSD64, for 64 times the rate of a CD; the 48 kHz family has the same names */
QString dsdRateName(int sampleRate);

#endif // PLAYER_ALBUM_H
