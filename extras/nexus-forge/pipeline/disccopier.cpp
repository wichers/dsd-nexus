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

#include "disccopier.h"

#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>
#include <QThread>

namespace {

const QString FOLDER_KEY = QStringLiteral("extract/last_output_dir");

} // namespace

double DiscCopier::Progress::percent() const
{
    return bytesTotal > 0 ? 100.0 * static_cast<double>(bytesDone) / static_cast<double>(bytesTotal)
                          : 0.0;
}

DiscCopier::DiscCopier(QObject *parent)
    : QObject(parent)
{
}

DiscCopier::~DiscCopier()
{
    cancel();
    endThread();
}

QString DiscCopier::suggestedPath(const DiscInfo &disc)
{
    const QString folder = QSettings().value(
        FOLDER_KEY, QStandardPaths::writableLocation(QStandardPaths::MusicLocation)).toString();
    return QDir(folder).filePath(disc.fileName + QStringLiteral(".iso"));
}

void DiscCopier::start(const QString &source, const QString &isoPath)
{
    if (isCopying())
        return;
    QSettings().setValue(FOLDER_KEY, QFileInfo(isoPath).absolutePath());
    m_source = source;
    m_path = isoPath;
    m_isCancelling = false;
    m_progress = Progress();
    m_rate.reset();

    m_thread = new QThread(this);
    m_worker = new ExtractWorker();
    m_worker->moveToThread(m_thread);
    connect(m_worker, &ExtractWorker::copyStarted, this,
            [this](const std::shared_ptr<DiscCopy> &copy) {
        if (!m_isCancelling)
            emit started(copy);
    });
    connect(m_worker, &ExtractWorker::progressUpdated, this, &DiscCopier::setProgress);
    connect(m_worker, &ExtractWorker::finished, this,
            [this](ExtractWorker::Result result, const QString &error) {
        endThread();
        emit finished(result, error);
    });
    m_thread->start();
    QMetaObject::invokeMethod(m_worker, [worker = m_worker, source, isoPath] {
        worker->run(source, isoPath);
    });
}

void DiscCopier::cancel()
{
    if (!m_worker)
        return;
    m_isCancelling = true;
    m_worker->cancel();
}

/** Waits without a limit: destroying a running thread ends the program */
void DiscCopier::endThread()
{
    if (!m_thread)
        return;
    m_thread->quit();
    m_thread->wait();
    delete m_worker;
    m_worker = nullptr;
    delete m_thread;
    m_thread = nullptr;
}

void DiscCopier::setProgress(quint64 bytesDone, quint64 bytesTotal, qint64 elapsedMs)
{
    m_rate.add(elapsedMs, static_cast<double>(bytesDone));
    m_progress.bytesDone = bytesDone;
    m_progress.bytesTotal = bytesTotal;
    m_progress.seconds = static_cast<double>(elapsedMs) / 1000.0;
    m_progress.bytesPerSecond = m_rate.perSecond();
    m_progress.secondsLeft = m_progress.bytesPerSecond > 0.0
        ? static_cast<double>(bytesTotal - bytesDone) / m_progress.bytesPerSecond : -1.0;
    emit progressChanged();
}
