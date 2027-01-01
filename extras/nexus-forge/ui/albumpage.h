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

#ifndef UI_ALBUMPAGE_H
#define UI_ALBUMPAGE_H

#include <QWidget>

#include "pipeline/album.h"

class AlbumCover;
class IconLabel;
class QButtonGroup;
class QGridLayout;
class QHBoxLayout;
class QLabel;
class QPushButton;
class QStackedWidget;
class TextLine;
class TrackTable;

/** @brief An album: its cover, texts, areas and tracks, or why it cannot be read */
class AlbumPage : public QWidget
{
    Q_OBJECT

public:
    explicit AlbumPage(QWidget *parent = nullptr);

    void showAlbum(const Album &album);
    TrackTable *tracks() const { return m_tracks; }

signals:
    void areasChosen(const QList<int> &channelTypes);
    void readAgainRequested();
    void closeRequested();

private:
    QWidget *createContent();
    QWidget *createMessage();
    void showMessage(const Album &album);
    void showFacts(const Album &album);
    void showAreas(const Album &album);

    QStackedWidget *m_pages;
    QWidget *m_content;
    QWidget *m_message;

    AlbumCover *m_cover;
    QLabel *m_title;
    TextLine *m_artist;
    QGridLayout *m_facts;
    QWidget *m_areas;
    QHBoxLayout *m_areaLayout;
    QButtonGroup *m_areaButtons;
    QString m_shownFacts;           ///< So that a text stays selected when something else changes
    TrackTable *m_tracks;

    IconLabel *m_messageIcon;
    QLabel *m_messageTitle;
    QLabel *m_messageText;
    QPushButton *m_readAgain;
    QPushButton *m_close;
};

#endif // UI_ALBUMPAGE_H
