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

#ifndef EXTRACTWORKER_H
#define EXTRACTWORKER_H

#include <QObject>
#include <QString>
#include <atomic>
#include <memory>

#include "disccopy.h"
#include "discinfo.h"

/**
 * @brief Worker object that performs raw SACD extraction on a background thread.
 *
 * This object must be moved to a QThread via moveToThread().
 * Call run() via QMetaObject::invokeMethod after the thread has started.
 *
 * Copies the disc in a PS3 drive (device path) or on a PS3 network server
 * (host:port) to an ISO file.
 *
 * Each call has a connection of its own that is closed before finished(),
 * because the PS3 server cannot handle two.
 */
class ExtractWorker : public QObject
{
    Q_OBJECT
public:
    enum Result { Succeeded, Failed, Cancelled };

    explicit ExtractWorker(QObject *parent = nullptr);
    ~ExtractWorker();

    /** @brief Request cancellation, from any thread and also before run() */
    void cancel();

signals:
    /** @brief The disc was opened; nothing was copied yet */
    void discRead(const DiscInfo &disc);

    /** @brief The copy can be converted from now on */
    void copyStarted(const std::shared_ptr<DiscCopy> &copy);

    /** @brief Sent a few times per second during a copy */
    void progressUpdated(quint64 bytesDone, quint64 bytesTotal, qint64 elapsedMs);

    /** @brief The end of either call */
    void finished(ExtractWorker::Result result, const QString &errorMessage);

public slots:
    /** @brief Only read what is on the disc */
    void readDisc(const QString &inputPath);

    /** @brief Copy the disc to an ISO file */
    void run(const QString &inputPath, const QString &outputPath);

private:
    /** @brief Do the work of one of the slots and report its end */
    template<typename Function> void guarded(Function work);

    /** @brief Extract the image; returns an error message, empty on success */
    QString extract(const QString &inputPath, const QString &outputPath);

    std::atomic<bool> m_cancelled;
    bool m_isCopyComplete;
};

#endif // EXTRACTWORKER_H
