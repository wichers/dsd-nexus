/*
 * DSD Nexus - Qt6 frontend for DSD audio conversion
 * Copyright (c) 2026 Alexander Wichers
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "extractworker.h"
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

namespace {

/* sacd_destroy() also closes the input */
using SacdReader = std::unique_ptr<sacd_t, decltype(&sacd_destroy)>;

/** Open a device, network address or image; returns an error message, empty on success */
QString openReader(const QString &inputPath, SacdReader &reader)
{
    reader.reset(sacd_create());
    if (!reader)
        return ExtractWorker::tr("Failed to create SACD reader.");
    if (sacd_init(reader.get(), inputPath.toUtf8().constData(), 1, 1) != SACD_OK) {
        return ExtractWorker::tr("No SACD could be opened at \"%1\".\n"
                                 "Check that the device path or network address is correct.")
            .arg(inputPath);
    }
    return QString();
}

} // namespace

ExtractWorker::ExtractWorker(QObject *parent)
    : QObject(parent)
    , m_cancelled(false)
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

    if (m_cancelled.load())
        emit finished(Cancelled, QString());
    else
        emit finished(error.isEmpty() ? Succeeded : Failed, error);
}

void ExtractWorker::readDisc(const QString &inputPath)
{
    guarded([&]() -> QString {
        SacdReader reader(nullptr, &sacd_destroy);
        const QString error = openReader(inputPath, reader);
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

    SacdReader readerPtr(nullptr, &sacd_destroy);
    const QString openError = openReader(inputPath, readerPtr);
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
        m_cancelled.store(false); /* Too late to cancel */
        emit progressUpdated(total_bytes, total_bytes, runTime.elapsed());
    }
    return QString();
}
