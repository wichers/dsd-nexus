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

#include "extractworker.h"
#include "discsource.h"
#include "services/applog.h"
#include "services/formatting.h"

#include <libsacd/sacd.h>

extern "C" {
#include <libsautil/sa_path.h>
}

#include <QElapsedTimer>
#include <QFileInfo>
#include <QStorageInfo>

#include <exception>
#include <memory>

#define CANCEL_INTERVAL_MS   50
#define REPORT_INTERVAL_MS   500

ExtractWorker::ExtractWorker(QObject *parent)
    : QObject(parent)
    , m_cancelled(false)
    , m_isCopyComplete(false)
{
}

ExtractWorker::~ExtractWorker()
{
}

void ExtractWorker::cancel()
{
    m_cancelled.store(true);
}

template<typename Function>
void ExtractWorker::guarded(Function work)
{
    QString error;

    /* An exception must not leave a slot, Qt would end the application */
    try {
        error = work();
    } catch (const std::exception &e) {
        error = QString::fromUtf8(e.what());
    } catch (...) {
        error = tr("Unknown error.");
    }
    if (!error.isEmpty())
        AppLog::error(QStringLiteral("SACD source: %1").arg(error));

    if (m_cancelled.load() && !m_isCopyComplete)
        emit finished(Cancelled, QString());
    else
        emit finished(error.isEmpty() ? Succeeded : Failed, error);
}

void ExtractWorker::readDisc(const QString &inputPath)
{
    guarded([&]() -> QString {
        const DiscSource::Claim claim(inputPath);
        if (!claim.refusal().isEmpty())
            return claim.refusal();
        DiscSource::Reader reader;
        const QString error = DiscSource::open(inputPath, reader);
        if (error.isEmpty() && !m_cancelled.load())
            emit discRead(DiscInfo::read(reader.get()));
        return error;
    });
}

void ExtractWorker::run(const QString &inputPath, const QString &outputPath)
{
    guarded([&]() { return extract(inputPath, outputPath); });
}

QString ExtractWorker::extract(const QString &inputPath, const QString &outputPath)
{
    if (sa_same_file(inputPath.toUtf8().constData(), outputPath.toUtf8().constData()))
        return tr("The source and the output are the same file.");

    /* Also for the copy, which has closed the disc when it reports its end */
    const DiscSource::Claim claim(inputPath);
    if (!claim.refusal().isEmpty())
        return claim.refusal();
    DiscSource::Reader readerPtr;
    const QString openError = DiscSource::open(inputPath, readerPtr);
    if (!openError.isEmpty() || m_cancelled.load())
        return openError;
    sacd_t *reader = readerPtr.get();
    emit discRead(DiscInfo::read(reader));

    /* Get total sectors */
    uint32_t total_sectors = 0;
    int rc = sacd_get_total_sectors(reader, &total_sectors);
    if (rc != 0 || total_sectors == 0)
        return tr("Failed to read disc size.");
    const quint64 total_bytes = static_cast<quint64>(total_sectors) * DiscCopy::SECTOR_BYTES;

    const QStorageInfo storage(QFileInfo(outputPath).absolutePath());
    if (storage.isValid() && static_cast<quint64>(storage.bytesAvailable()) < total_bytes) {
        return tr("The disc needs %1, but only %2 is free in \"%3\".")
            .arg(Formatting::size(total_bytes),
                 Formatting::size(static_cast<quint64>(storage.bytesAvailable())),
                 QFileInfo(outputPath).absolutePath());
    }

    const auto copy = std::make_shared<DiscCopy>(readerPtr.release(), outputPath);
    QElapsedTimer runTime;
    runTime.start();
    qint64 last_report = 0;
    emit progressUpdated(0, total_bytes, 0);
    if (copy->wait(0) == SACD_COPY_RUNNING)
        emit copyStarted(copy);

    sacd_copy_state_t state;
    while ((state = copy->wait(CANCEL_INTERVAL_MS)) == SACD_COPY_RUNNING) {
        if (m_cancelled.load())
            copy->cancel();
        const qint64 now = runTime.elapsed();
        if (now - last_report >= REPORT_INTERVAL_MS) {
            emit progressUpdated(copy->bytesDone(), total_bytes, now);
            last_report = now;
        }
    }

    if (state == SACD_COPY_FAILED)
        return copy->failure();
    if (state == SACD_COPY_COMPLETE) {
        m_isCopyComplete = true; /* Too late to cancel */
        emit progressUpdated(total_bytes, total_bytes, runTime.elapsed());
    }
    return QString();
}
