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

#ifndef FAKEOUTPUT_H
#define FAKEOUTPUT_H

#include "player/audiooutput.h"

/** @brief Output without a sound device: the test decides how much is played */
class FakeOutput : public AudioOutput
{
    Q_OBJECT

public:
    void setDevice(const QAudioDevice &) override {}
    QList<DsdOutputInfo> dsdOutputs() const override { return dsdDevices; }
    void setDsdOutput(const DsdOutputInfo &output) override { dsdOutput = output; }
    OutputCapabilities capabilities() override;
    void start(quint64 stream, const StreamFormat &format) override;
    void stop() override { isPlaying = false; }
    void close() override;
    void suspend() override { isPlaying = false; }
    void resume() override { isPlaying = true; }
    void setVolume(double value) override { volume = value; }

    /** @brief Take samples from the queue as a sound device does; returns them */
    QByteArray play(double seconds);
    /** @brief Fail like a device that is unplugged */
    void unplug() { emit failed(stream, QStringLiteral("unplugged")); }

    OutputCapabilities device{{48000}, 2, {}};     ///< The part for DSD is that of dsdOutput
    QList<DsdOutputInfo> dsdDevices;
    DsdOutputInfo dsdOutput;
    StreamFormat format;
    quint64 stream = 0;
    int starts = 0;
    bool isPlaying = false;
    bool isOpen = false;
    double volume = -1.0;
};

#endif // FAKEOUTPUT_H
