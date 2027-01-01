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

#ifndef UI_DISCSPAGE_H
#define UI_DISCSPAGE_H

#include <QTimer>
#include <QWidget>

#include "pipeline/dsdpipeparameters.h"

class AlbumPage;
class ConvertStrip;
class CopyStrip;
class QAction;
class QMenu;
class QStackedWidget;
class SelectionPage;
class Session;
struct Album;

/** @brief The selected albums, and what can be done with them: listen, convert, copy and close */
class DiscsPage : public QWidget
{
    Q_OBJECT

public:
    explicit DiscsPage(Session &session, QWidget *parent = nullptr);

    /** @brief The albums that are shown and that the commands are for; empty while it is hidden */
    void setAlbums(const QList<int> &ids);

    /** @brief Add commands to menus of the window */
    void fillFileMenu(QMenu *menu);
    void fillEditMenu(QMenu *menu);
    void fillConvertMenu(QMenu *menu);

    /** @brief Play the first track of the album, if there is one that can be played */
    void startPlaying();
    bool canPlay() const;

signals:
    /** @brief canPlay() can have another result */
    void changed();

private:
    void createActions();
    void connectAll();
    /** @brief The album, if there is one and it is readable; else nullptr */
    const Album *readyAlbum() const;
    QList<const Album *> shownAlbums() const;

    void refresh();
    void refreshSoon();
    void refreshPlaying();
    void refreshStrip();
    void refreshCopy();

    void close();
    void editSettings();
    void copyDisc();
    void tickAll(bool isChosen);
    void addTasks(bool startsNow);
    /** @brief Ask about tasks that wait or run already. Returns false if the user cancels. */
    bool leaveOutDuplicates(QList<DsdPipeParameters> *tasks);

    Session &m_session;
    QList<int> m_ids;
    DsdPipeParameters m_settings;       ///< For the albums that are added
    QTimer m_later;

    QStackedWidget *m_pages;
    AlbumPage *m_album;
    SelectionPage *m_selection;
    CopyStrip *m_copyStrip;
    ConvertStrip *m_convertStrip;

    QAction *m_copy;
    QAction *m_close;
    QAction *m_editSettings;
    QAction *m_tickAll;
    QAction *m_untickAll;
    QAction *m_convert;
    QAction *m_add;
};

#endif // UI_DISCSPAGE_H
