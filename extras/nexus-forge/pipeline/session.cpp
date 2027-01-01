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

#include "session.h"
#include "discsource.h"

Session::Session(AudioOutput &output, QSettings &settings)
    : player(output)
    , discPlayer(player, library)
    , devices(player, settings)
{
    connect(&library, &DiscLibrary::sourceNeeded, &discPlayer, &DiscPlayer::stopUsing);
    connect(&queue, &ConversionQueue::sourceNeeded, &discPlayer, &DiscPlayer::stopUsing);

    connect(&copier, &DiscCopier::started, this, [this](const std::shared_ptr<DiscCopy> &copy) {
        /* The copy of an image file is only another file */
        if (DiscSource::isDisc(copier.source()))
            library.useCopy(m_copiedAlbum, copier.path(), copy);
    });
    connect(&copier, &DiscCopier::finished, this, [this](ExtractWorker::Result result) {
        const bool isComplete = result == ExtractWorker::Succeeded;
        library.endCopy(m_copiedAlbum, isComplete);
        if (isComplete && !DiscSource::isDisc(copier.source()))
            library.fileChanged(copier.path());
        m_copiedAlbum = 0;
    });
}

void Session::copyAlbum(int id, const QString &isoPath)
{
    const Album *album = library.album(id);
    if (!album || copier.isCopying())
        return;
    const QString source = album->path();
    m_copiedAlbum = id;
    discPlayer.stopUsing(source);
    discPlayer.stopUsing(isoPath);      /* It is replaced, and can be open as another album */
    copier.start(source, isoPath);
}

bool Session::isCopied(const Album &album) const
{
    return copier.isCopying() && album.id == m_copiedAlbum;
}
