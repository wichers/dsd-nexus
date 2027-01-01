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

#include "entrylooks.h"
#include "albumcover.h"
#include "pipeline/session.h"
#include "services/formatting.h"

#include <QCoreApplication>

#include <algorithm>

namespace {

struct Text {
    Q_DECLARE_TR_FUNCTIONS(EntryLooks)
};

/** A running task is more important than one that waits, and so on */
int rankOf(const ConversionTask &task)
{
    switch (task.status) {
    case ConversionTask::Running:
    case ConversionTask::Stopping:  return 3;
    case ConversionTask::Queued:    return 2;
    case ConversionTask::Failed:    return 1;
    case ConversionTask::Finished:  return 0;
    }
    return 0;
}

/** The most important task of an album, and of those the newest; nullptr without tasks */
const ConversionTask *taskOf(const Album &album, const ConversionQueue &queue)
{
    const ConversionTask *result = nullptr;
    for (int row = 0; row < queue.count(); ++row) {
        const ConversionTask &task = queue.at(row);
        const bool isOfAlbum = std::any_of(album.sources.cbegin(), album.sources.cend(),
                                           [&](const Album::Source &each) { return task.converts(each.path, each.disc); });
        if (isOfAlbum && (!result || rankOf(task) >= rankOf(*result)))
            result = &task;
    }
    return result;
}

void describeTask(const ConversionTask &task, EntryLook *look)
{
    look->detail = task.stateText();
    switch (task.status) {
    case ConversionTask::Queued:
        look->detailIcon = QStringLiteral("clock");
        break;
    case ConversionTask::Failed:
        look->detailIcon = QStringLiteral("circle-x");
        look->tone = Tone::Bad;
        break;
    case ConversionTask::Finished:
        look->detailIcon = task.hasProblems() ? QStringLiteral("triangle-exclamation-point")
                                              : QStringLiteral("circle-check");
        look->tone = task.hasProblems() ? Tone::Warning : Tone::Good;
        break;
    case ConversionTask::Running:
    case ConversionTask::Stopping:
        break;
    }
}

} // namespace

EntryLook EntryLooks::ofAlbum(const Album &album, const Session &session)
{
    EntryLook look;
    look.title = album.name();
    look.picture = album.thumbnail;
    switch (album.state) {
    case Album::Reading:
        look.detail = Text::tr("Reading...");
        look.icon = QStringLiteral("disc-3");
        return look;
    case Album::Unreadable:
        look.detail = Text::tr("Cannot be read");
        look.tone = Tone::Bad;
        look.icon = QStringLiteral("triangle-exclamation-point");
        return look;
    case Album::Ready:
        break;
    }

    look.icon = missingCoverIcon(album.disc());
    if (album.id == session.discPlayer.albumId() && session.player.state() != Player::State::Stopped) {
        look.sign = session.player.state() == Player::State::Playing ? QStringLiteral("volume-2")
                                                             : QStringLiteral("pause");
    }
    const ConversionTask *task = taskOf(album, session.queue);
    if (album.copy && !(task && task->isActive()))
        look.detail = Text::tr("Copying to ISO");
    else if (task)
        describeTask(*task, &look);
    else
        look.detail = album.isDisc() ? album.path() : album.disc().artist;
    return look;
}

EntryLook EntryLooks::ofQueue(const ConversionQueue &queue)
{
    EntryLook look;
    look.title = Text::tr("Queue");
    look.icon = QStringLiteral("list-music");
    look.detail = queue.progressText();
    if (queue.isBusy())
        look.percent = queue.progress().percent;
    return look;
}

EntryLook EntryLooks::ofCopy(const DiscCopier &copier)
{
    EntryLook look;
    look.title = Text::tr("Copying");
    look.icon = QStringLiteral("download");
    look.percent = copier.progress().percent();
    const QString percent = QStringLiteral("%1%").arg(static_cast<int>(look.percent));
    if (copier.isCancelling())
        look.detail = Text::tr("Cancelling...");
    else if (copier.progress().secondsLeft < 0.0)
        look.detail = percent;
    else
        look.detail = Text::tr("%1 · %2 left").arg(percent, Formatting::duration(copier.progress().secondsLeft));
    return look;
}
