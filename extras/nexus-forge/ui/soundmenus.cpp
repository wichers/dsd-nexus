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

#include "soundmenus.h"
#include "player/sounddevices.h"

#include <QActionGroup>
#include <QCoreApplication>
#include <QMenu>

#include <functional>

namespace {

struct Text {
    Q_DECLARE_TR_FUNCTIONS(SoundMenus)
};

/**
 * Offer one choice out of a list
 * @param chosen Index in names, or -1 for the first item
 */
void addChoice(QMenu *menu, const QString &firstText, const QStringList &names, int chosen,
               const std::function<void(int)> &choose)
{
    QActionGroup *group = nullptr;
    const auto add = [&](const QString &text, int index) {
        QAction *action = menu->addAction(text);
        if (!group)
            group = new QActionGroup(action);       /* Goes with the actions when the menu is cleared */
        action->setCheckable(true);
        action->setChecked(index == chosen);
        group->addAction(action);
        QObject::connect(action, &QAction::triggered, menu, [choose, index] { choose(index); });
    };
    add(firstText, -1);
    menu->addSeparator();
    for (int i = 0; i < names.size(); ++i) {
        /* The system can have an "&" in the name of a device */
        add(QString(names.at(i)).replace(QLatin1Char('&'), QLatin1String("&&")), i);
    }
}

} // namespace

void SoundMenus::addAudioDevices(QMenu *menu, SoundDevices &devices)
{
    addChoice(menu, Text::tr("System Default"), devices.audioDevices(), devices.audioDeviceIndex(),
              [&devices](int index) { devices.setAudioDevice(index); });
}

void SoundMenus::addDsdOutputs(QMenu *menu, SoundDevices &devices)
{
    devices.updateDsdOutputs();
    addChoice(menu, Text::tr("Convert to PCM"), devices.dsdOutputs(), devices.dsdOutputIndex(),
              [&devices](int index) { devices.setDsdOutput(index); });
}
