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

#ifndef DISCINFO_H
#define DISCINFO_H

#include <QByteArray>
#include <QMetaType>
#include <QString>
#include <QVector>

struct sacd_s;

/** @brief One track of an area */
struct TrackInfo {
    int number = 0;             ///< In the area, from 1
    QString title;
    QString performer;
    QString composer;
    QString songwriter;
    QString isrc;
    double seconds = 0.0;
    double playSeconds = 0.0;   ///< With the pause behind it, which is heard when it is played
    quint32 playFrames = 0;     ///< The same in whole frames of 1/75 second
};

/** @brief The stereo or multichannel version of an album */
struct AreaInfo {
    int channelType = 0;        ///< dsdpipe_channel_type_t
    int channels = 0;
    QString speakers;           ///< Such as "Stereo", "5.1" or "5 channels"
    quint32 sampleRate = 0;
    bool dst = false;           ///< Compressed with DST
    double compression = 0.0;   ///< Uncompressed size divided by stored size, 0 if unknown
    QVector<TrackInfo> tracks;

    double seconds() const;
    /** @brief "Stereo" or "Multichannel" @param channelType dsdpipe_channel_type_t */
    static QString nameOf(int channelType);
    QString name() const { return nameOf(channelType); }
    QString rateName() const;   ///< "DSD64"
    QString summary() const;    ///< "2 ch, DSD64, DST 2.1:1, 5 tracks, 45:44"
};

/**
 * @brief What a disc image or audio file contains
 *
 * Reading opens the source, which can take long on a network, so it belongs
 * on a worker thread. Texts that the source does not have are empty.
 */
struct DiscInfo {
    int sourceType = 0;         ///< dsdpipe_source_type_t
    quint64 size = 0;           ///< Bytes of the image or file
    QString title;
    QString artist;
    QString label;
    QString copyright;
    QString catalogNumber;
    QString genre;
    QString released;           ///< "1999", "1999-09" or "1999-09-14"
    int discNumber = 0;
    int discTotal = 0;
    bool hybrid = false;        ///< Also has a CD layer
    QString fileName;           ///< Suggested name for a copy, without extension
    QByteArray cover;           ///< Contents of an image file, or empty
    QVector<AreaInfo> areas;    ///< Stereo first

    bool isValid() const { return !areas.isEmpty(); }
    QString sourceName() const; ///< "SACD", "DSF" or "DSDIFF"

    /** @brief The area of a channel type, or nullptr */
    const AreaInfo *area(int channelType) const;

    /** @brief Whether both were read from the same disc, which can be another one in the same drive */
    bool isSameDisc(const DiscInfo &other) const;

    /**
     * @brief Read a DSF or DSDIFF file, or the SACD in an image, drive or server
     * @param error Receives the reason if the result is not valid
     */
    static DiscInfo read(const QString &path, QString *error);

    /** @brief Read the disc an open reader is connected to; selects other areas of it */
    static DiscInfo read(struct sacd_s *reader);
};

Q_DECLARE_METATYPE(DiscInfo)

#endif // DISCINFO_H
