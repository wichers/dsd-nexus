/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Threads that convert the channels of a decoder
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

#ifndef LIBDSDPCM_CHANNEL_WORKERS_H
#define LIBDSDPCM_CHANNEL_WORKERS_H

#include <cstddef>
#include <functional>

#include <libsautil/sa_tpool.h>

class ChannelWorkers {
public:
    /** Uses at most one thread per channel, among them the one that calls run() */
    explicit ChannelWorkers(size_t channels);
    ~ChannelWorkers();
    ChannelWorkers(const ChannelWorkers&) = delete;
    ChannelWorkers& operator=(const ChannelWorkers&) = delete;

    /** Calls task(0) to task(count - 1) and rethrows an exception of any of them */
    void run(size_t count, const std::function<void(size_t)>& task);

private:
    int threads_;                       // Besides the calling thread
    sa_tpool *pool_ = nullptr;
    sa_tpool_process *queue_ = nullptr;
};

#endif /* LIBDSDPCM_CHANNEL_WORKERS_H */
