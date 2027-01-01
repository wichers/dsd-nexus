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

#include "selectionpage.h"
#include "albumcover.h"
#include "bigtext.h"
#include "iconlabel.h"
#include "icons.h"
#include "pipeline/album.h"
#include "pipeline/discsource.h"
#include "services/formatting.h"
#include "tableparts.h"
#include "textblock.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>

namespace {

constexpr int PICTURE_SIZE = 36;
constexpr int ROW_PADDING = 6;

enum Column { PictureColumn, AlbumColumn, ArtistColumn, AreaColumn, TracksColumn, LengthColumn };

QTreeWidgetItem *createRow(const Album &album)
{
    const QList<Album::Track> tracks = album.shownTracks();
    int chosen = 0;
    double seconds = 0.0;
    for (const Album::Track &track : tracks) {
        if (track.isChosen) {
            ++chosen;
            seconds += track.info.seconds;
        }
    }
    QStringList areas;
    for (const int type : album.channelTypes)
        areas << AreaInfo::nameOf(type);

    auto *row = new QTreeWidgetItem;
    row->setIcon(PictureColumn, album.thumbnail.isNull()
                                    ? Icons::icon(missingCoverIcon(album.disc()), QPalette::PlaceholderText)
                                    : QIcon(QPixmap::fromImage(album.thumbnail)));
    row->setText(AlbumColumn, album.name());
    row->setText(ArtistColumn, album.disc().artist);
    row->setText(AreaColumn, areas.join(QStringLiteral(" + ")));
    row->setText(TracksColumn, chosen == tracks.size()
                                   ? QString::number(chosen)
                                   : SelectionPage::tr("%1 of %2").arg(chosen).arg(tracks.size()));
    row->setText(LengthColumn, Formatting::duration(seconds));
    row->setTextAlignment(LengthColumn, Qt::AlignRight | Qt::AlignVCenter);
    for (const int column : {AlbumColumn, ArtistColumn})
        row->setToolTip(column, row->text(column).toHtmlEscaped());
    return row;
}

} // namespace

SelectionPage::SelectionPage(QWidget *parent)
    : QWidget(parent)
    , m_title(new QLabel(this))
    , m_albums(new QTreeWidget(this))
    , m_reading(new QLabel(this))
    , m_skipped(new QWidget(this))
    , m_skippedText(new TextBlock(m_skipped, Tone::Bad))
{
    m_title->setFont(bigText(m_title->font(), 1.5));
    auto *hint = new QLabel(tr("Select one of them on the left to choose its tracks or listen to it."), this);
    hint->setForegroundRole(QPalette::PlaceholderText);
    hint->setWordWrap(true);

    m_albums->setObjectName(QStringLiteral("selection"));
    m_albums->setAccessibleName(tr("Selected albums"));
    m_albums->setHeader(new TableHeader(m_albums));
    m_albums->setHeaderLabels({QString(), tr("Album"), tr("Artist"), tr("Area"), tr("Tracks"), tr("Length")});
    m_albums->headerItem()->setTextAlignment(LengthColumn, Qt::AlignRight | Qt::AlignVCenter);
    m_albums->setItemDelegate(new TableDelegate(ROW_PADDING, m_albums));
    m_albums->setIconSize({PICTURE_SIZE, PICTURE_SIZE});
    m_albums->setRootIsDecorated(false);
    m_albums->setUniformRowHeights(true);
    m_albums->setSelectionMode(QAbstractItemView::NoSelection);
    m_albums->setFocusPolicy(Qt::NoFocus);
    m_albums->setFrameShape(QFrame::NoFrame);
    m_albums->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    QHeaderView *header = m_albums->header();
    header->setSectionResizeMode(QHeaderView::ResizeToContents);
    header->setSectionResizeMode(AlbumColumn, QHeaderView::Stretch);
    header->setSectionResizeMode(ArtistColumn, QHeaderView::Stretch);

    m_reading->setForegroundRole(QPalette::PlaceholderText);
    m_skippedText->setObjectName(QStringLiteral("skipped"));
    auto *skippedIcon = new IconLabel(16, m_skipped);
    skippedIcon->setIcon(QStringLiteral("triangle-exclamation-point"), Tone::Bad);
    auto *skipped = new QHBoxLayout(m_skipped);
    skipped->setContentsMargins(0, 0, 0, 0);
    skipped->setSpacing(8);
    skipped->addWidget(skippedIcon, 0, Qt::AlignTop);
    skipped->addWidget(m_skippedText, 1);

    auto *head = new QVBoxLayout();
    head->setContentsMargins(20, 16, 20, 12);
    head->setSpacing(2);
    head->addWidget(m_title);
    head->addWidget(hint);
    auto *foot = new QVBoxLayout();
    foot->setContentsMargins(20, 8, 20, 10);
    foot->addWidget(m_reading);
    foot->addWidget(m_skipped);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addLayout(head);
    layout->addWidget(m_albums, 1);
    layout->addLayout(foot);
}

void SelectionPage::showAlbums(const QList<const Album *> &albums)
{
    m_title->setText(tr("%1 albums selected").arg(albums.size()));
    m_albums->clear();
    QStringList skipped;
    int reading = 0;
    for (const Album *album : albums) {
        switch (album->state) {
        case Album::Ready:
            m_albums->addTopLevelItem(createRow(*album));
            break;
        case Album::Reading:
            ++reading;
            break;
        case Album::Unreadable:
            skipped << tr("%1 is skipped: %2").arg(DiscSource::name(album->path()), album->error);
            break;
        }
    }
    m_reading->setText(reading == 1 ? tr("Reading 1 file...") : tr("Reading %1 files...").arg(reading));
    m_reading->setVisible(reading > 0);

    m_skippedText->setText(skipped.join(QLatin1Char('\n')));
    m_skipped->setVisible(!skipped.isEmpty());
}
