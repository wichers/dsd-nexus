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

#include "emptypage.h"
#include "bigtext.h"
#include "iconlabel.h"
#include "icons.h"
#include "primarybutton.h"

#include <QAction>
#include <QHBoxLayout>
#include <QLabel>
#include <QVBoxLayout>

EmptyPage::EmptyPage(QAction *openFiles, QAction *openDisc, QWidget *parent)
    : QWidget(parent)
{
    auto *icon = new IconLabel(72, this);
    icon->setIcon(QStringLiteral("disc-3"), Tone::Muted);
    auto *title = new QLabel(tr("Drop SACD images, DSF or DSDIFF files here"), this);
    title->setFont(bigText(title->font(), 1.5));
    auto *hint = new QLabel(tr("Listen to them first, and convert them to DSF, DSDIFF, WAV, FLAC or WavPack."),
                            this);
    hint->setForegroundRole(QPalette::PlaceholderText);
    for (QLabel *label : {title, hint}) {
        label->setAlignment(Qt::AlignCenter);
        label->setWordWrap(true);
    }

    auto *files = new PrimaryButton(tr("Open Files..."), this);
    files->setObjectName(QStringLiteral("openFiles"));
    auto *disc = new QPushButton(Icons::icon(QStringLiteral("hard-drive")), tr("Open Disc..."), this);
    disc->setToolTip(tr("In a PS3 drive, or in a player on the network"));
    disc->setVisible(openDisc->isVisible());
    connect(files, &QPushButton::clicked, openFiles, &QAction::trigger);
    connect(disc, &QPushButton::clicked, openDisc, &QAction::trigger);

    auto *buttons = new QHBoxLayout();
    buttons->addStretch();
    buttons->addWidget(files);
    buttons->addWidget(disc);
    buttons->addStretch();
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(40, 20, 40, 20);
    layout->setSpacing(12);
    layout->addStretch();
    layout->addWidget(icon, 0, Qt::AlignHCenter);
    layout->addWidget(title);
    layout->addWidget(hint);
    layout->addSpacing(8);
    layout->addLayout(buttons);
    layout->addStretch();
}
