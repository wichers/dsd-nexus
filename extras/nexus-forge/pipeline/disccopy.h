/*
 * DSD Nexus - Qt6 frontend for DSD audio conversion
 * Copyright (c) 2026 Alexander Wichers
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef DISCCOPY_H
#define DISCCOPY_H

#include <QString>
#include <atomic>

#include <libsacd/sacd.h>

/**
 * @brief A copy of a disc to an ISO file, which can be converted while it is made
 *
 * Shared by the ExtractWorker that makes it and the tasks that convert it. The
 * functions can be called from any thread.
 */
class DiscCopy
{
public:
    static constexpr quint64 SECTOR_BYTES = 2048;

    /** @brief Start to copy an open disc, which belongs to the copy from now on */
    DiscCopy(sacd_t *disc, const QString &isoPath);
    /** @brief Cancels a copy that is still running; all inputs must be closed */
    ~DiscCopy();
    DiscCopy(const DiscCopy &) = delete;
    DiscCopy &operator=(const DiscCopy &) = delete;

    /** @brief Wait for the end of the copy; the ExtractWorker does this until then */
    sacd_copy_state_t wait(unsigned timeoutMs);
    void cancel();

    /** @brief Whether the copy goes on, as far as wait() knows; does not wait for the disk */
    bool isRunning() const { return m_running.load(); }

    quint64 bytesDone() const;

    /** @brief Why conversions cannot go on, or empty if they can */
    QString failure() const;

    /** @brief A source for dsdpipe_set_source_sacd_input(), also after the copy is complete */
    sacd_input_t *openInput();

private:
    sacd_copy_t *m_copy;
    std::atomic<bool> m_running;
    std::atomic<bool> m_cancelled;
};

#endif // DISCCOPY_H
