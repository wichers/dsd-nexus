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

#include "ps3driveworker.h"
#include "discsource.h"
#include "services/applog.h"

#include <libps3drive/ps3drive.h>

#include <exception>
#include <memory>

namespace {

struct DriveCloser {
    void operator()(ps3drive_t *handle) const { ps3drive_close(handle); }
};
struct PairingFreer {
    void operator()(ps3drive_pairing_ctx_t *ctx) const { ps3drive_pairing_free(ctx); }
};

QString errorDetail(ps3drive_t *handle, ps3drive_error_t err)
{
    QString detail = QString::fromUtf8(ps3drive_get_error(handle));
    return detail.isEmpty() ? QString::fromUtf8(ps3drive_error_string(err)) : detail;
}

} // namespace

Ps3DriveWorker::Ps3DriveWorker(QObject *parent)
    : QObject(parent)
{
}

Ps3DriveWorker::~Ps3DriveWorker()
{
}

void Ps3DriveWorker::authenticate(const QString &devicePath)
{
    runOperation(&Ps3DriveWorker::doAuthenticate, devicePath);
}

void Ps3DriveWorker::pair(const QString &devicePath)
{
    runOperation(&Ps3DriveWorker::doPair, devicePath);
}

void Ps3DriveWorker::runOperation(
    int (Ps3DriveWorker::*operation)(const QString &, QString &),
    const QString &devicePath)
{
    QString message;
    int result = -1;

    /* An exception must not leave a slot, Qt would end the application */
    try {
        const DiscSource::Claim claim(devicePath);
        message = claim.refusal();
        if (message.isEmpty())
            result = (this->*operation)(devicePath, message);
    } catch (const std::exception &e) {
        message = tr("Drive operation failed: %1").arg(QString::fromUtf8(e.what()));
    } catch (...) {
        message = tr("Drive operation failed: unknown error.");
    }

    if (result != 0)
        AppLog::error(QStringLiteral("PS3 drive %1: %2").arg(devicePath, message));
    emit finished(result, message);
}

int Ps3DriveWorker::doAuthenticate(const QString &devicePath, QString &message)
{
    ps3drive_t *opened = nullptr;
    ps3drive_error_t err = ps3drive_open(devicePath.toUtf8().constData(), &opened);
    std::unique_ptr<ps3drive_t, DriveCloser> handle(opened);
    if (err != PS3DRIVE_OK) {
        message = tr("Failed to open drive \"%1\": %2")
                      .arg(devicePath, QString::fromUtf8(ps3drive_error_string(err)));
        return -1;
    }

    err = ps3drive_authenticate(handle.get());
    if (err != PS3DRIVE_OK) {
        message = tr("BD authentication failed: %1").arg(errorDetail(handle.get(), err));
        return -1;
    }

    message = tr("BD authentication successful.");
    return 0;
}

int Ps3DriveWorker::doPair(const QString &devicePath, QString &message)
{
    ps3drive_pairing_ctx_t *created = nullptr;
    ps3drive_error_t err = ps3drive_pairing_create_default(&created);
    std::unique_ptr<ps3drive_pairing_ctx_t, PairingFreer> ctx(created);
    if (err != PS3DRIVE_OK) {
        message = tr("Failed to create pairing context: %1")
                      .arg(QString::fromUtf8(ps3drive_error_string(err)));
        return -1;
    }

    ps3drive_t *opened = nullptr;
    err = ps3drive_open(devicePath.toUtf8().constData(), &opened);
    std::unique_ptr<ps3drive_t, DriveCloser> handle(opened);
    if (err != PS3DRIVE_OK) {
        message = tr("Failed to open drive \"%1\": %2")
                      .arg(devicePath, QString::fromUtf8(ps3drive_error_string(err)));
        return -1;
    }

    err = ps3drive_pair(handle.get(), ctx.get());
    if (err != PS3DRIVE_OK) {
        message = tr("Drive pairing failed: %1").arg(errorDetail(handle.get(), err));
        return -1;
    }

    message = tr("Drive pairing completed successfully.");
    return 0;
}
