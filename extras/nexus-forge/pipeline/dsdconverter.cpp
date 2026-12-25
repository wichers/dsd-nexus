/*
 * DSD Nexus - Qt6 frontend for DSD audio conversion
 * Copyright (c) 2026 Alexander Wichers
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "dsdconverter.h"
#include "dsdworker.h"
#include "dsdpipeparameters.h"

#include <QThread>
#include <QDebug>

DsdConverter::DsdConverter(QObject *parent)
    : QObject(parent)
    , m_thread(nullptr)
    , m_worker(nullptr)
    , m_progress(0.0)
    , m_run(0)
{
}

DsdConverter::~DsdConverter()
{
    stop();
}

bool DsdConverter::start(const DsdPipeParameters &param)
{
    if (m_thread)
        return false;

    m_progress = 0.0;
    m_errorMessage.clear();

    /* Create worker and thread */
    m_thread = new QThread(this);
    m_worker = new DsdWorker(); /* no parent - will be moved to thread */

    m_worker->moveToThread(m_thread);

    /* Queued signals still arrive after stop() has deleted their worker */
    const quint64 run = ++m_run;
    connect(m_worker, &DsdWorker::progressUpdated, this,
            [this, run](int trackNum, int trackTotal, float trackPct, float totalPct,
                        const QString &title, const QString &sink) {
                if (run == m_run)
                    onWorkerProgress(trackNum, trackTotal, trackPct, totalPct, title, sink);
            }, Qt::QueuedConnection);
    connect(m_worker, &DsdWorker::finished, this,
            [this, run](int resultCode, const QString &errMsg) {
                if (run == m_run)
                    onWorkerFinished(resultCode, errMsg);
            }, Qt::QueuedConnection);

    /* Start the thread */
    m_thread->start();

    /* Invoke run() on the worker (in its thread) */
    QMetaObject::invokeMethod(m_worker, "run",
                              Qt::QueuedConnection,
                              Q_ARG(DsdPipeParameters, param));

    return true;
}

void DsdConverter::stop()
{
    if (!m_thread)
        return;

    ++m_run;
    m_worker->cancel();
    endWorkerThread();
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

double DsdConverter::progress() const
{
    return m_progress;
}

QString DsdConverter::errorMessage() const
{
    return m_errorMessage;
}

void DsdConverter::onWorkerProgress(int trackNum, int trackTotal,
                                     float trackPct, float totalPct,
                                     const QString &title, const QString &sink)
{
    m_progress = static_cast<double>(totalPct);
    emit progressRefreshed(static_cast<int>(totalPct));
    emit trackProgress(trackNum, trackTotal, trackPct, totalPct, title, sink);
}

void DsdConverter::onWorkerFinished(int resultCode, const QString &errMsg)
{
    m_errorMessage = errMsg;
    endWorkerThread();

    emit finished(resultCode == 0 ? 0 : 1);
}
