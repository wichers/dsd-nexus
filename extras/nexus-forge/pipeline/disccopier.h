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

#ifndef PIPELINE_DISCCOPIER_H
#define PIPELINE_DISCCOPIER_H

#include <QObject>

#include "extractworker.h"
#include "progressstats.h"

class QThread;

/** @brief Copies a disc to an ISO file, one at a time */
class DiscCopier : public QObject
{
    Q_OBJECT

public:
    struct Progress {
        quint64 bytesDone = 0;
        quint64 bytesTotal = 0;
        double seconds = 0.0;           ///< Since the start
        double bytesPerSecond = 0.0;    ///< Over the last seconds, 0 until it is known
        double secondsLeft = -1.0;      ///< Negative until it is known

        double percent() const;
    };

    explicit DiscCopier(QObject *parent = nullptr);
    /** @brief Cancels the copy and waits for its end */
    ~DiscCopier() override;

    /** @brief The file for a copy of this disc, in the folder that was used the last time */
    static QString suggestedPath(const DiscInfo &disc);

    bool isCopying() const { return m_thread != nullptr; }
    bool isCancelling() const { return m_isCancelling; }
    const QString &source() const { return m_source; }      ///< Of the current or last copy
    const QString &path() const { return m_path; }          ///< The image that it makes
    const Progress &progress() const { return m_progress; }

    /** @brief Replaces an existing file, when the copy is complete */
    void start(const QString &source, const QString &isoPath);
    /** @brief finished() follows when it has ended */
    void cancel();

signals:
    /** @brief The copy can be read from now on */
    void started(const std::shared_ptr<DiscCopy> &copy);
    void progressChanged();
    void finished(ExtractWorker::Result result, const QString &error);

private:
    void setProgress(quint64 bytesDone, quint64 bytesTotal, qint64 elapsedMs);
    void endThread();

    QThread *m_thread = nullptr;
    ExtractWorker *m_worker = nullptr;
    bool m_isCancelling = false;
    QString m_source;
    QString m_path;
    Progress m_progress;
    RateMeter m_rate;
};

#endif // PIPELINE_DISCCOPIER_H
