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

#include "fakeoutput.h"

OutputCapabilities FakeOutput::capabilities()
{
    OutputCapabilities capabilities = device;
    if (dsdOutput.isNull())
        capabilities.dsd = {};
    return capabilities;
}

void FakeOutput::close()
{
    isPlaying = false;
    isOpen = false;
}

void FakeOutput::start(quint64 number, const StreamFormat &audioFormat)
{
    ++starts;
    stream = number;
    format = audioFormat;
    isPlaying = true;
    isOpen = true;
    m_queue.play(number, audioFormat.silence());
}

QByteArray FakeOutput::play(double seconds)
{
    if (!isPlaying)
        return QByteArray();
    return m_queue.read(qRound64(seconds * format.frameRate()) * format.frameBytes());
}
