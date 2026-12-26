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

#include "channel_workers.h"

#include <algorithm>
#include <atomic>
#include <exception>
#include <new>

#include <libsautil/cpu.h>

namespace {

struct Work {
    Work(const std::function<void(size_t)>& task, size_t count) : task(task), count(count) {}

    const std::function<void(size_t)>& task;
    size_t count;
    std::atomic<size_t> next{0};
    std::atomic<bool> failed{false};
    std::exception_ptr error;
};

/** Every thread takes the next task until none are left */
void *do_work(void *arg)
{
    Work& work = *static_cast<Work *>(arg);

    try {
        for (size_t i = work.next++; i < work.count; i = work.next++) {
            work.task(i);
        }
    } catch (...) {
        if (!work.failed.exchange(true)) {
            work.error = std::current_exception();
        }
    }
    return nullptr;
}

} // namespace

ChannelWorkers::ChannelWorkers(size_t channels)
    : threads_(static_cast<int>(std::min<size_t>(channels, std::max(sa_cpu_count(), 1))) - 1)
{
    if (threads_ == 0) {
        return;
    }
    pool_ = sa_tpool_init(threads_);
    if (!pool_) {
        throw std::bad_alloc();
    }
    queue_ = sa_tpool_process_init(pool_, threads_, 1);
    if (!queue_) {
        sa_tpool_destroy(pool_);
        throw std::bad_alloc();
    }
}

ChannelWorkers::~ChannelWorkers()
{
    if (pool_) {
        sa_tpool_process_destroy(queue_);
        sa_tpool_destroy(pool_);
    }
}

void ChannelWorkers::run(size_t count, const std::function<void(size_t)>& task)
{
    Work work(task, count);

    /* A thread that cannot be started leaves its share to the others */
    for (int i = 0; i < threads_; i++) {
        sa_tpool_dispatch(pool_, queue_, do_work, &work);
    }
    do_work(&work);
    if (queue_) {
        sa_tpool_process_flush(queue_);
    }
    if (work.error) {
        std::rethrow_exception(work.error);
    }
}
