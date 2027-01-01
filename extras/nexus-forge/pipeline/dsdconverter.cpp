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

#include "dsdconverter.h"
#include "dsdworker.h"
#include "dsdpipeparameters.h"

#include <libdsdpipe/dsdpipe.h>

#include <QThread>

DsdConverter::DsdConverter(QObject *parent)
    : QObject(parent)
    , m_thread(nullptr)
    , m_worker(nullptr)
{
}

DsdConverter::~DsdConverter()
{
    if (m_thread) {
        cancel();
        endWorkerThread();
    }
}

bool DsdConverter::start(const DsdPipeParameters &param)
{
    if (m_thread)
        return false;

    m_thread = new QThread(this);
    m_worker = new DsdWorker(); /* no parent - will be moved to thread */
    m_worker->moveToThread(m_thread);

    connect(m_worker, &DsdWorker::outputDirChosen, this, &DsdConverter::outputDirChosen);
    connect(m_worker, &DsdWorker::progressUpdated, this, &DsdConverter::progressUpdated);
    connect(m_worker, &DsdWorker::finished, this, &DsdConverter::onWorkerFinished);

    m_thread->start();
    QMetaObject::invokeMethod(m_worker, "run", Qt::QueuedConnection,
                              Q_ARG(DsdPipeParameters, param));
    return true;
}

void DsdConverter::cancel()
{
    if (m_worker)
        m_worker->cancel();
}

/* Waits without a limit: destroying a running thread ends the application */
void DsdConverter::endWorkerThread()
{
    m_thread->quit();
    m_thread->wait();

    delete m_worker;
    m_worker = nullptr;
    delete m_thread;
    m_thread = nullptr;
}

bool DsdConverter::isRunning() const
{
    return m_thread != nullptr;
}

void DsdConverter::onWorkerFinished(int resultCode, const QString &errorMessage,
                                    const AudioProblems &problems)
{
    endWorkerThread();

    Result result = Failed;
    if (resultCode == DSDPIPE_OK)
        result = Succeeded;
    else if (resultCode == DSDPIPE_ERROR_CANCELLED)
        result = Cancelled;
    emit finished(result, errorMessage, problems);
}
