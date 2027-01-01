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

#ifndef DSDWORKER_H
#define DSDWORKER_H

#include <QElapsedTimer>
#include <QMutex>
#include <QObject>
#include <atomic>
#include "audioproblems.h"
#include "dsdpipeparameters.h"
#include "progressstats.h"

struct dsdpipe_s;
typedef struct dsdpipe_s dsdpipe_t;

/**
 * @brief Worker object that runs dsdpipe_run() on a background thread.
 *
 * This object must be moved to a QThread via moveToThread().
 * Call run() via QMetaObject::invokeMethod or signal-slot after the
 * thread has started.
 *
 * The progress callback bridges from the C callback to Qt signals
 * using QMetaObject::invokeMethod(Qt::QueuedConnection).
 */
class DsdWorker : public QObject
{
    Q_OBJECT
public:
    explicit DsdWorker(QObject *parent = nullptr);
    ~DsdWorker();

    /** @brief Request cancellation, from any thread and also before run() */
    void cancel();

signals:
    /** @brief The folder that receives the files, sent before they are written */
    void outputDirChosen(const QString &path);
    /** @brief Sent a few times per second */
    void progressUpdated(const ConversionProgress &progress);
    void finished(int resultCode, const QString &errorMessage, const AudioProblems &problems);

public slots:
    void run(DsdPipeParameters param);

private:
    QMutex m_pipeMutex;     ///< Guards m_pipe against cancel() from the GUI thread
    dsdpipe_t *m_pipe;
    std::atomic<bool> m_cancelled;
    QElapsedTimer m_runTime;
    qint64 m_lastReportMs;
    int m_tracksStarted;    ///< Position of the current track in the selection
    int m_currentTrack;

    int convert(const DsdPipeParameters &param, QString &errorMessage);
    void destroyPipeline();
    /** @param errorMessage Receives a reason that the result does not tell */
    int configurePipeline(const DsdPipeParameters &param, AlbumFolder &albumFolder,
                          QString &errorMessage);
    AudioProblems audioProblems(const DsdPipeParameters &param) const;

    static int progressCallback(const struct dsdpipe_progress_s *progress,
                                    void *userdata);
};

#endif // DSDWORKER_H
