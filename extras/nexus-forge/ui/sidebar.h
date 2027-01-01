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

#ifndef UI_SIDEBAR_H
#define UI_SIDEBAR_H

#include <QImage>
#include <QListView>
#include <QWidget>

#include <functional>

#include "tones.h"

class DiscLibrary;
class QMenu;
class QPushButton;
class QStandardItemModel;

/** @brief What an entry of the sidebar shows */
struct EntryLook {
    QString title;
    QString detail;             ///< Under the title
    Tone tone = Tone::Muted;    ///< Of the detail
    QString detailIcon;         ///< Name of an icon before the detail, or empty
    QImage picture;
    QString icon;               ///< In place of a picture that is missing
    QString sign;               ///< Name of an icon at the end, or empty
    double percent = -1.0;      ///< Of a bar; negative without one
};

/** @brief A list of entries, whose looks come from a function */
class EntryList : public QListView
{
    Q_OBJECT

public:
    using Look = std::function<EntryLook(int row)>;

    EntryList(const Look &look, QWidget *parent = nullptr);

    EntryLook look(int row) const { return m_look(row); }

    /** @brief Make it as high as its entries */
    void fitHeight();

private:
    Look m_look;
};

/** @brief The albums that are open, and what the program is doing */
class Sidebar : public QWidget
{
    Q_OBJECT

public:
    using AlbumLook = std::function<EntryLook(int row)>;

    /** @param openMenu Of the button that opens albums */
    Sidebar(DiscLibrary &library, QMenu *openMenu, const AlbumLook &look, QWidget *parent = nullptr);

    /** @brief IDs of the selected albums, in the order of the list; empty if the queue is selected */
    QList<int> selectedAlbums() const;
    void selectAlbums(const QList<int> &ids);
    void selectAllAlbums();
    void selectQueue();
    bool isQueueSelected() const;

    /** @brief Show other looks for the same entries */
    void updateAlbums();
    void setQueue(const EntryLook &look);
    /** @param look Of the copy that is going on, or nullptr */
    void setCopy(const EntryLook *look);

signals:
    /** @brief There are other selected albums, or the queue is selected instead */
    void selectionChanged();
    void copyActivated();

private:
    enum ActivityRow { QueueRow, CopyRow };

    DiscLibrary &m_library;
    QPushButton *m_open;
    EntryList *m_albums;
    EntryList *m_activity;
    QStandardItemModel *m_activityModel;
    QList<EntryLook> m_activityLooks;
    bool m_isSelecting = false;     ///< This class changes the selection, in more than one step
};

#endif // UI_SIDEBAR_H
