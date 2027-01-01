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

#include "dsddevice.h"

QList<const DsdBackend *> DsdBackend::all()
{
#if defined(Q_OS_WIN)
    return {&wasapiBackend, &asioBackend};
#elif defined(Q_OS_MACOS)
    return {&coreAudioBackend};
#elif defined(Q_OS_LINUX)
    return {&alsaBackend};
#else
    return {};
#endif
}

QList<int> DsdDevice::sampleRates()
{
    QList<int> rates;
    for (const int base : {44100, 48000}) {
        for (int factor = 64; factor <= 512; factor *= 2)
            rates << base * factor;
    }
    return rates;
}

DsdSupport DsdDevice::supportOf(const std::function<bool(int sampleRate, int channels)> &canPlay)
{
    DsdSupport support;
    for (const int rate : sampleRates()) {
        if (canPlay(rate, 2))
            support.sampleRates << rate;
        if (canPlay(rate, 6))
            support.multichannelRates << rate;
    }
    if (support.sampleRates.isEmpty())
        support.error = noDsdText();
    return support;
}
