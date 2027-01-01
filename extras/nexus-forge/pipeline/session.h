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

#ifndef PIPELINE_SESSION_H
#define PIPELINE_SESSION_H

#include <QObject>

#include "conversionqueue.h"
#include "disccopier.h"
#include "disclibrary.h"
#include "discplayer.h"
#include "player/player.h"
#include "player/sounddevices.h"

/**
 * @brief Everything that the program works with, without a window
 *
 * The parts do not know each other. This class makes them share drives, servers and copies.
 */
class Session : public QObject
{
    Q_OBJECT

public:
    /** @param output Has to live longer than the session, like the settings */
    Session(AudioOutput &output, QSettings &settings);

    /** @brief Copy a disc to an ISO file. The album uses the copy from the moment that it can be read. */
    void copyAlbum(int id, const QString &isoPath);
    /** @brief It cannot be closed or copied now */
    bool isCopied(const Album &album) const;

    DiscLibrary library;
    Player player;
    DiscPlayer discPlayer;
    SoundDevices devices;
    DiscCopier copier;
    ConversionQueue queue;

private:
    int m_copiedAlbum = 0;
};

#endif // PIPELINE_SESSION_H
