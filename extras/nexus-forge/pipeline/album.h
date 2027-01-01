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

#ifndef PIPELINE_ALBUM_H
#define PIPELINE_ALBUM_H

#include "dsdpipeparameters.h"

#include <QHash>
#include <QImage>
#include <QList>
#include <QSet>

/**
 * @brief An album that is open, and what the user chose to hear and convert of it
 *
 * It comes from one image, file or disc, or from the loose files of its tracks.
 */
struct Album {
    enum State { Reading, Ready, Unreadable };

    /** @brief An image, drive, server or file */
    struct Source {
        QString path;
        DiscInfo disc;
        QHash<int, QSet<int>> skipped;  ///< Numbers of the tracks that are left out, by channel type
    };

    struct Track {
        int channelType = 0;
        int source = 0;                 ///< In sources
        TrackInfo info;
        bool isChosen = true;
    };

    int id = 0;                         ///< Never used for another album
    State state = Reading;
    QString error;                      ///< Why it is unreadable
    QList<Source> sources;              ///< Never empty
    std::shared_ptr<DiscCopy> copy;     ///< Makes the source, if it is not complete yet
    QImage thumbnail;                   ///< Small cover
    QList<int> channelTypes;            ///< Chosen areas

    const QString &path() const { return sources.first().path; }
    /** @brief Texts of the album. Its areas have the tracks of the first source only. */
    const DiscInfo &disc() const { return sources.first().disc; }
    /** @brief Title, or the name of the source while there is none */
    QString name() const;
    /** @brief The source in words, such as "Hybrid SACD, 1.2 GB" */
    QString sourceText() const;
    bool isDisc() const;                ///< In a drive or on a server
    /** @brief Contents of an image file, or empty */
    QByteArray cover() const;

    /** @brief Channel types of the areas that it has, stereo first */
    QList<int> areas() const;
    /** @brief An area with the tracks of all sources */
    AreaInfo area(int channelType) const;
    QList<Track> tracks(int channelType) const;
    /** @brief Tracks of the chosen areas, one area after the other */
    QList<Track> shownTracks() const;
    /** @brief Title of a track, or another name if it has none */
    QString titleOf(const Track &track) const;

    /** @brief One task for each source and chosen area with chosen tracks */
    QList<DsdPipeParameters> tasks(const DsdPipeParameters &settings) const;
};

#endif // PIPELINE_ALBUM_H
