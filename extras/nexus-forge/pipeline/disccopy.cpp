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

#include "disccopy.h"

#include <QCoreApplication>

#include <new>

DiscCopy::DiscCopy(sacd_t *disc, const QString &isoPath)
    : m_copy(sacd_copy_start(disc, isoPath.toUtf8().constData()))
    , m_running(true)
    , m_cancelled(false)
{
    if (!m_copy)
        throw std::bad_alloc();
}

DiscCopy::~DiscCopy()
{
    sacd_copy_destroy(m_copy);
}

sacd_copy_state_t DiscCopy::wait(unsigned timeoutMs)
{
    const sacd_copy_state_t state = sacd_copy_wait(m_copy, timeoutMs);
    if (state != SACD_COPY_RUNNING)
        m_running.store(false);
    return state;
}

void DiscCopy::cancel()
{
    m_cancelled.store(true);
    sacd_copy_cancel(m_copy);
}

quint64 DiscCopy::bytesDone() const
{
    uint32_t done = 0;
    uint32_t total = 0;
    sacd_copy_get_progress(m_copy, &done, &total);
    return static_cast<quint64>(done) * SECTOR_BYTES;
}

QString DiscCopy::failure() const
{
    switch (sacd_copy_wait(m_copy, 0)) {
    case SACD_COPY_COMPLETE:
        return QString();
    case SACD_COPY_FAILED:
        return QCoreApplication::translate("DiscCopy", "The disc could not be copied: %1.")
            .arg(QString::fromUtf8(sacd_copy_get_error(m_copy)));
    default:
        /* Conversions stop before the drive does */
        return m_cancelled.load()
                   ? QCoreApplication::translate("DiscCopy", "The copy of the disc was cancelled.")
                   : QString();
    }
}

sacd_input_t *DiscCopy::openInput()
{
    return sacd_copy_open_input(m_copy);
}
