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

#include <QMainWindow>
#include <QTimer>

class CoverView;
class ElidedLabel;
class JumpSlider;
class PlayerController;
class QLabel;
class QToolButton;
class QTreeView;

/** @brief The window, which looks like that of Nexus Forge */
class PlayerWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit PlayerWindow(PlayerController &controller, QWidget *parent = nullptr);

protected:
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    void changeEvent(QEvent *event) override;

private:
    void createActions();
    void createMenus();
    void createToolBar();
    void createStatusBar();
    void createShortcuts();
    QWidget *createTrackList();
    QWidget *createDetails();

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

    PlayerController &m_controller;

    QAction *m_openFiles;
    QAction *m_openFolder;
    QAction *m_play;
    QAction *m_stop;
    QAction *m_previous;
    QAction *m_next;
    QAction *m_stereo;
    QAction *m_multichannel;
    QMenu *m_deviceMenu;
    QMenu *m_dsdMenu;

    QTreeView *m_tracks;
    QToolButton *m_hint;            ///< In the empty list
    QLabel *m_error;
    QTimer m_errorTimer;

    QWidget *m_album;               ///< Details of what plays
    QLabel *m_noAlbum;              ///< Instead of them
    CoverView *m_cover;
    ElidedLabel *m_heading;
    ElidedLabel *m_trackText;
    QLabel *m_position;
    JumpSlider *m_seekBar;
    QLabel *m_duration;
    ElidedLabel *m_albumText;

    ElidedLabel *m_output;
    QLabel *m_speaker = nullptr;
    JumpSlider *m_volume;
};

#endif // UI_PLAYERWINDOW_H
