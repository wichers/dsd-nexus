/*
 * DSD Nexus - Qt6 frontend for DSD audio conversion
 * Copyright (c) 2026 Alexander Wichers
 *
 * Based on MystiQ by Maikel Llamaret Heredia (GPLv3)
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#ifndef CONVERTLIST_H
#define CONVERTLIST_H

#include <QElapsedTimer>
#include <QList>
#include <QWidget>

#include "conversiontask.h"
#include "pipeline/dsdconverter.h"

class QAction;
class QModelIndex;
class QTreeWidget;
class QTreeWidgetItem;

/** @brief The queue of conversions: shows the tasks and runs them one after another */
class ConvertList : public QWidget
{
    Q_OBJECT
public:
    explicit ConvertList(QWidget *parent = nullptr);
    ~ConvertList();

    void addTasks(const QList<DsdPipeParameters> &paramList);

    bool isBusy() const { return m_busy; }
    int count() const;
    int countWithStatus(ConversionTask::Status status) const;
    /** @brief Finished tasks with silent spots in a track */
    int damagedCount() const;
    /** @brief Finished tasks that cut off a track because it was too loud */
    int loudCount() const;
    int selectedCount() const;

    /** @brief Whether a selected task can be changed or removed, so is not running */
    bool canChangeSelection() const;

    /** @brief The first selected task, or else the running one, or nullptr */
    const ConversionTask *currentTask() const;

    /** @brief State of all tasks together */
    struct QueueProgress {
        double percent = 0.0;       ///< By playing time
        double secondsLeft = -1.0;  ///< Negative if not known yet
        qint64 elapsedMs = 0;       ///< Of this session
    };
    QueueProgress queueProgress() const;

signals:
    void started();
    /** @brief The last task ended, or the user stopped the queue */
    void stopped(bool byUser);
    void itemSelectionChanged();
    /** @brief Something about currentTask() or the queue changed */
    void tasksChanged();
    void customContextMenuRequested(const QPoint &pos);
    void filesDropped(const QStringList &files);

public slots:
    /** @brief Convert the queued tasks; does nothing if that is already going on */
    void start();

    /** @brief Stop after the current step; the running task is queued again */
    void stop();

    void removeSelectedItems();
    void removeCompletedItems();
    void clear();

    /** @brief Edit the output settings of the selected tasks in a dialog */
    void editSelectedParameters();
    void changeSelectedOutputDirectory();

    /** @brief Open the folder that the current task wrote to, or will write to */
    void openOutputFolder();

    /** @brief Convert the selected tasks again */
    void retrySelectedItems();
    /** @brief Convert the failed tasks again */
    void retryFailed();

private slots:
    void slotFinished(DsdConverter::Result result, const QString &errorMessage,
                      const AudioProblems &problems);
    void slotProgress(const ConversionProgress &progress);
    void slotDoubleClick(const QModelIndex &index);
    void slotHeaderContextMenu(const QPoint &point);

private:
    Q_DISABLE_COPY(ConvertList)

    class ListEventFilter;

    QTreeWidget *m_list;
    DsdConverter *m_converter;
    ConversionTask *m_running;      ///< The task that m_converter works on
    bool m_busy;
    QElapsedTimer m_sessionTime;

    void addTask(const DsdPipeParameters &param);
    bool startNextTask();
    void endSession(bool byUser);
    void resetTask(ConversionTask *task);
    void updateTask(ConversionTask *task);
    void removeItems(const QList<QTreeWidgetItem *> &items);
    QList<ConversionTask *> tasks() const;
    /** @brief The selected tasks that are not running */
    QList<ConversionTask *> changeableTasks() const;
    static ConversionTask *taskOf(const QTreeWidgetItem *item);
    void showBackgroundImage(bool show);
    void restoreColumns();
};

#endif // CONVERTLIST_H
