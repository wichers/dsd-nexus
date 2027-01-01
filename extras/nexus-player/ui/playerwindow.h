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

#ifndef UI_PLAYERWINDOW_H
#define UI_PLAYERWINDOW_H

#include <QTimer>
#include <QWidget>

class CoverView;
class ElidedLabel;
class HintButton;
class JumpSlider;
class PlayerController;
class QAction;
class QLabel;
class QListView;
class QMenu;

/** @brief The window: menus, the album with its tracks, the position and the buttons */
class PlayerWindow : public QWidget
{
    Q_OBJECT

public:
    explicit PlayerWindow(PlayerController &controller, QWidget *parent = nullptr);

protected:
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    void createActions();
    void createShortcuts();
    QWidget *createMenuBar();
    QWidget *createAlbum();
    QWidget *createDetails();
    QWidget *createSeekRow();
    QWidget *createControls();

    void openFiles();
    void openFolder();
    void togglePlaying();
    void fillDeviceMenu();
    void fillDsdMenu();

    void refresh();
    void showTrack();
    void showPosition();
    void showVolume();
    void showError(const QString &message);
    void placeError();

    PlayerController &m_controller;

    QAction *m_openFiles;
    QAction *m_openFolder;
    QAction *m_quit;
    QAction *m_play;
    QAction *m_stop;
    QAction *m_previous;
    QAction *m_next;
    QAction *m_stereo;
    QAction *m_multichannel;
    QMenu *m_deviceMenu;
    QMenu *m_dsdMenu;

    QWidget *m_content;             ///< Everything; the file dialogs do not get its colours
    HintButton *m_hint;             ///< Instead of the album
    QWidget *m_album;
    QWidget *m_details;
    CoverView *m_cover;
    ElidedLabel *m_title;
    ElidedLabel *m_artist;
    ElidedLabel *m_published;
    ElidedLabel *m_format;
    ElidedLabel *m_output;
    QWidget *m_areaChoice;
    QListView *m_tracks;

    QLabel *m_position;
    JumpSlider *m_seekBar;
    QLabel *m_duration;
    QLabel *m_speaker;
    JumpSlider *m_volume;

    QLabel *m_error;                ///< Above the other parts
    QTimer m_errorTimer;
};

#endif // UI_PLAYERWINDOW_H
