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

#ifndef UI_QUEUEPAGE_H
#define UI_QUEUEPAGE_H

#include <QWidget>

class ConversionQueue;
class Fold;
class QAction;
class QLabel;
class QMenu;
class QSplitter;
class QTreeView;
class TaskDetails;
class TextLine;

/** @brief The tasks with their progress, and what can be done with them */
class QueuePage : public QWidget
{
    Q_OBJECT

public:
    explicit QueuePage(ConversionQueue &queue, QWidget *parent = nullptr);

    /** @brief Add commands for tasks and the list to menus of the window */
    void fillEditMenu(QMenu *menu);
    void fillConvertMenu(QMenu *menu);

    QSplitter *splitter() const { return m_splitter; }
    /** @brief The list of what takes the time in a running task */
    Fold *steps() const;

protected:
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    void createActions();
    QLayout *createHead();
    void createTable();
    QList<int> selectedRows() const;
    /** @brief The task whose details are shown: a selected one, or else the running or first one;
     *         -1 without tasks */
    int currentRow() const;
    /** @brief The selected tasks, or else the one that is shown */
    QList<int> commandRows() const;
    /** @brief Of those, the ones that do not run */
    QList<int> changeableRows() const;
    void refresh();

    void editSettings();
    void changeOutputFolder();
    void explainUnchanged();
    void openOutputFolder();
    void showTaskMenu(const QPoint &position);

    ConversionQueue &m_queue;
    TextLine *m_summary;
    QSplitter *m_splitter;
    QTreeView *m_tasks;
    QLabel *m_empty;
    TaskDetails *m_details;
    QWidget *m_startButton = nullptr;
    QWidget *m_stopButton = nullptr;

    QAction *m_start;
    QAction *m_stop;
    QAction *m_retryFailed;
    QAction *m_removeFinished;
    QAction *m_clear;
    /* For the selected tasks */
    QAction *m_settings;
    QAction *m_folder;
    QAction *m_openFolder;
    QAction *m_retry;
    QAction *m_remove;
};

#endif // UI_QUEUEPAGE_H
