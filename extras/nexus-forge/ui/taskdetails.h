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

#ifndef UI_TASKDETAILS_H
#define UI_TASKDETAILS_H

#include <QScrollArea>

#include "pipeline/conversionqueue.h"

class AlbumCover;
class Fold;
class QCheckBox;
class QGridLayout;
class QLabel;
class QProgressBar;
class QPushButton;
class TextBlock;
class TextLine;

/** @brief Everything about one task: its tracks while it waits, its progress, or its result */
class TaskDetails : public QScrollArea
{
    Q_OBJECT
public:
    explicit TaskDetails(QWidget *parent = nullptr);

    /** @param task Not kept */
    void showTask(const ConversionTask &task);

    /** @brief The list of what takes the time */
    Fold *steps() const { return m_steps; }

signals:
    void retryRequested();
    void openFolderRequested();
    void settingsRequested();
    void trackTicked(int number, bool isChosen);

private:
    struct WorkRow {
        QLabel *name;
        QProgressBar *share;
        QLabel *percent;
        QLabel *speed;
    };

    QLayout *createHead();
    QWidget *createProgress();
    QWidget *createResult();
    QWidget *createTracks();
    void showState(const ConversionTask &task);
    void showWork(const QVector<ProgressStats::Work> &work);
    void showResult(const ConversionTask &task);
    void showTracks(const ConversionTask &task);

    AlbumCover *m_cover;
    TextLine *m_title;
    TextLine *m_summary;
    TextLine *m_state;

    QWidget *m_progress;        ///< Only for a running task
    QProgressBar *m_bar;
    QLabel *m_numbers;
    Fold *m_steps;
    QGridLayout *m_workLayout;
    QVector<WorkRow> m_workRows;

    QWidget *m_result;          ///< Only for a task that has ended
    TextBlock *m_message;
    QLabel *m_resultNumbers;
    TextLine *m_path;
    QPushButton *m_retry;
    QPushButton *m_openFolder;

    QWidget *m_tracks;          ///< Only for a task that waits
    QGridLayout *m_trackLayout;
    QVector<QCheckBox *> m_ticks;
    int m_ticksTask = 0;        ///< ID of the task that they are for
};

#endif // UI_TASKDETAILS_H
