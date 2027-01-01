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

#ifndef DSDCONVERTER_H
#define DSDCONVERTER_H

#include <QObject>

#include "audioproblems.h"
#include "progressstats.h"

class QThread;
class DsdWorker;
struct DsdPipeParameters;

/**
 * @brief Runs one conversion at a time on a worker thread
 */
class DsdConverter : public QObject
{
    Q_OBJECT
public:
    enum Result { Succeeded, Failed, Cancelled };

    explicit DsdConverter(QObject *parent = nullptr);
    /** @brief Cancels a running conversion and waits for it */
    ~DsdConverter();

    /** @return false if a conversion is still running */
    bool start(const DsdPipeParameters &param);

    /** @brief Ask a running conversion to stop; finished() follows when it has */
    void cancel();
    bool isRunning() const;

signals:
    void outputDirChosen(const QString &path);
    void progressUpdated(const ConversionProgress &progress);
    /**
     * @param errorMessage Empty unless the conversion failed
     */
    void finished(DsdConverter::Result result, const QString &errorMessage,
                  const AudioProblems &problems);

private:
    void onWorkerFinished(int resultCode, const QString &errorMessage,
                          const AudioProblems &problems);
    void endWorkerThread();

    QThread *m_thread;
    DsdWorker *m_worker;
};

#endif // DSDCONVERTER_H
