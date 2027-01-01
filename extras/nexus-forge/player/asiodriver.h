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

#ifndef PLAYER_ASIODRIVER_H
#define PLAYER_ASIODRIVER_H

#include <windows.h>
#include <unknwn.h>

/**
 * @brief Binary interface of ASIO drivers, as far as an output of DSD needs it
 *
 * Declared here because the licence of the SDK does not go with that of this program. Only for
 * 64-bit programs: the methods have another calling convention in 32-bit ones.
 */
namespace Asio {

static_assert(sizeof(void *) == 8, "The calling convention is that of 64-bit programs");

constexpr long OK = 0;
constexpr long FUTURE_OK = 0x3f4847a0;          ///< Success of IDriver::future()

/* Selectors of IDriver::future() */
constexpr long SET_IO_FORMAT = 0x23111961;

/* Selectors of Callbacks::message() */
constexpr long SELECTOR_SUPPORTED = 1;
constexpr long ENGINE_VERSION = 2;
constexpr long RESET_REQUEST = 3;

enum SampleType : long {
    Int24Lsb = 17,
    Int32Lsb = 18,
    Int32Lsb24 = 27,                            ///< The low 24 bits of 32
    DsdInt8Lsb1 = 32,                           ///< The first sample is the lowest bit
    DsdInt8Msb1 = 33
};

#pragma pack(push, 4)

struct IoFormat {
    enum Type : long { Pcm = 0, Dsd = 1 };
    long type;
    char future[512 - sizeof(long)];
};

struct ChannelInfo {
    long channel;
    long isInput;
    long isActive;
    long group;
    long type;
    char name[32];
};

struct BufferInfo {
    long isInput;
    long channel;
    void *buffers[2];
};

struct Callbacks {
    void (*bufferSwitch)(long index, long isDirect);
    void (*sampleRateChanged)(double rate);
    long (*message)(long selector, long value, void *data, double *option);
    void *(*bufferSwitchTimeInfo)(void *time, long index, long isDirect);
};

#pragma pack(pop)

/** @brief COM object of a driver; the ID of its class is also that of the interface */
struct IDriver : public IUnknown {
    virtual long init(void *window) = 0;        ///< Not zero if it worked, unlike the others
    virtual void getDriverName(char *name) = 0;
    virtual long getDriverVersion() = 0;
    virtual void getErrorMessage(char *text) = 0;
    virtual long start() = 0;
    virtual long stop() = 0;
    virtual long getChannels(long *inputs, long *outputs) = 0;
    virtual long getLatencies(long *input, long *output) = 0;
    virtual long getBufferSize(long *min, long *max, long *preferred, long *granularity) = 0;
    virtual long canSampleRate(double rate) = 0;
    virtual long getSampleRate(double *rate) = 0;
    virtual long setSampleRate(double rate) = 0;
    virtual long getClockSources(void *clocks, long *count) = 0;
    virtual long setClockSource(long index) = 0;
    virtual long getSamplePosition(void *position, void *time) = 0;
    virtual long getChannelInfo(ChannelInfo *info) = 0;
    virtual long createBuffers(BufferInfo *infos, long channels, long size, Callbacks *callbacks) = 0;
    virtual long disposeBuffers() = 0;
    virtual long controlPanel() = 0;
    virtual long future(long selector, void *option) = 0;
    virtual long outputReady() = 0;
};

} // namespace Asio

#endif // PLAYER_ASIODRIVER_H
