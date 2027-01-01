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

#ifndef UI_PLAYERBAR_H
#define UI_PLAYERBAR_H

#include <QFrame>

class DiscPlayer;
class IconLabel;
class JumpSlider;
class Player;
class QAction;
class QLabel;
class QMenu;
class QPushButton;
class SoundDevices;
class TextLine;

/** @brief What is played, and the controls of the player */
class PlayerBar : public QFrame
{
    Q_OBJECT

public:
    PlayerBar(Player &player, DiscPlayer &discPlayer, SoundDevices &devices, QWidget *parent = nullptr);

    /** @brief Add the commands of the player to a menu of the window */
    void fillMenu(QMenu *menu);

    /** @brief Without a track, Play asks for one with startRequested() */
    void offerStart(bool isOffered);

signals:
    void startRequested();

private:
    void createActions();
    QLayout *createButtons();
    QLayout *createTrack();
    QLayout *createSound();
    void toggle();
    void fillSoundMenu(QMenu *menu);
    void refresh();
    void showPosition();
    QString details() const;

    Player &m_player;
    DiscPlayer &m_discPlayer;
    SoundDevices &m_devices;
    bool m_isStartOffered = false;

    QAction *m_play;
    QAction *m_stop;
    QAction *m_previous;
    QAction *m_next;
    TextLine *m_title;
    TextLine *m_details;
    QLabel *m_position;
    JumpSlider *m_seekBar;
    QLabel *m_duration;
    IconLabel *m_speaker;
    JumpSlider *m_volume;
    QPushButton *m_sound;
};

#endif // UI_PLAYERBAR_H
