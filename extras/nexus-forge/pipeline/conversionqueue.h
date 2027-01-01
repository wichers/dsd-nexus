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

#ifndef PIPELINE_CONVERSIONQUEUE_H
#define PIPELINE_CONVERSIONQUEUE_H

#include <QAbstractTableModel>
#include <QElapsedTimer>

#include <memory>
#include <vector>

#include "dsdconverter.h"
#include "dsdpipeparameters.h"
#include "progressstats.h"

/** @brief One album area in the queue */
struct ConversionTask {
    enum Status { Queued, Running, Stopping, Finished, Failed };

    int id = 0;                 ///< Never used for another task
    DsdPipeParameters param;
    Status status = Queued;
    bool isOfThisRun = false;   ///< Ended since the queue was started
    ProgressStats stats;        ///< Of the current or last conversion
    QString outputPath;         ///< Folder that it writes to, empty before that
    QString error;              ///< Why it failed
    AudioProblems problems;     ///< Of a finished task
    quint64 outputBytes = 0;    ///< Size of the finished files, 0 if unknown

    /** @brief A running task cannot be changed or removed */
    bool isActive() const { return status == Running || status == Stopping; }
    bool hasEnded() const { return status == Finished || status == Failed; }
    bool hasProblems() const { return !problems.damaged.isEmpty() || !problems.loud.isEmpty(); }
    /** @brief Whether it is for this disc in this source */
    bool converts(const QString &source, const DiscInfo &disc) const;
    QString title() const;
    /** @brief Such as "15% · 3:54 left" or "Finished, too loud" */
    QString stateText() const;
};

/** @brief The tasks, which it converts one after another in their order */
class ConversionQueue : public QAbstractTableModel
{
    Q_OBJECT

public:
    enum Column { AlbumColumn, ArtistColumn, TracksColumn, FormatsColumn, ProgressColumn, ColumnCount };

    /** @brief Of the tasks that were or will be converted since the start */
    struct Progress {
        int position = 0;           ///< Of the running task, from 1
        int total = 0;
        double percent = 0.0;       ///< By the amount of audio
        double secondsLeft = -1.0;  ///< Negative until it is known
    };

    explicit ConversionQueue(QObject *parent = nullptr);
    /** @brief Cancels the running task and waits for its end */
    ~ConversionQueue() override;

    int count() const { return static_cast<int>(m_tasks.size()); }
    int countOf(ConversionTask::Status status) const;
    int endedCount() const;
    const ConversionTask &at(int row) const { return *m_tasks.at(static_cast<size_t>(row)); }
    /** @brief The task that is converted now, or nullptr */
    const ConversionTask *running() const;
    bool isBusy() const { return m_runningId != 0; }
    Progress progress() const;
    /** @brief Whether a task for the same area of the same disc still waits or runs */
    bool isPending(const DsdPipeParameters &param) const;
    /** @brief How far it is, such as "3 of 4 · 9:39 left" or "3 tasks, 1 ended" */
    QString progressText() const;
    /** @brief All tasks in words, such as "3 finished, 1 failed" */
    QString summary() const;

    void add(const QList<DsdPipeParameters> &tasks);
    /** @brief Convert what is queued, if that is not going on */
    void start();
    /** @brief Cancel the running task, which is then queued again */
    void stop();
    /** @brief Convert ended tasks again */
    void retry(const QList<int> &rows);
    void retryFailed();

    /* These leave out the running task */
    void remove(const QList<int> &rows);
    void removeFinished();
    void clear();
    /** @return Whether all could be changed */
    bool setSettings(const QList<int> &rows, const DsdPipeParameters &settings);
    bool setOutputFolder(const QList<int> &rows, const QString &folder);
    /** @brief Choose a track of a queued task. The last one cannot be left out. */
    void setTrackChosen(int row, int number, bool isChosen);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    int columnCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override;
    Qt::ItemFlags flags(const QModelIndex &index) const override;
    Qt::DropActions supportedDropActions() const override { return Qt::MoveAction; }
    QStringList mimeTypes() const override;
    QMimeData *mimeData(const QModelIndexList &indexes) const override;
    /** @brief Moves the dragged tasks. Returns false, because the view has nothing to remove. */
    bool dropMimeData(const QMimeData *data, Qt::DropAction action, int row, int column,
                      const QModelIndex &parent) override;

signals:
    void started();
    /** @brief The last task ended, or the user stopped the queue */
    void stopped(bool byUser);
    /** @brief A drive or server will be read, so nothing else may use it */
    void sourceNeeded(const QString &source);

private:
    ConversionTask &task(int row) { return *m_tasks.at(static_cast<size_t>(row)); }
    int runningRow() const;
    void notify(int row);
    bool startNext();
    void setProgress(const ConversionProgress &progress);
    void finishTask(DsdConverter::Result result, const QString &error, const AudioProblems &problems);
    template<typename Predicate> void removeIf(Predicate predicate);
    template<typename Change> bool changeTasks(const QList<int> &rows, Change change);
    void move(const QList<int> &ids, int row);

    DsdConverter m_converter;
    std::vector<std::unique_ptr<ConversionTask>> m_tasks;
    int m_runningId = 0;
    int m_lastId = 0;
};

#endif // PIPELINE_CONVERSIONQUEUE_H
