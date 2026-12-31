/*
 * DSD Nexus - Qt6 frontend for DSD audio conversion
 * Copyright (c) 2026 Alexander Wichers
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef CONVERSIONTASK_H
#define CONVERSIONTASK_H

#include <QString>

#include "pipeline/audioproblems.h"
#include "pipeline/dsdpipeparameters.h"
#include "pipeline/progressstats.h"

class QTreeWidgetItem;

/** @brief One entry of the conversion queue */
struct ConversionTask {
    enum Status { Queued, Running, Stopping, Finished, Failed };

    DsdPipeParameters param;
    QTreeWidgetItem *item = nullptr;
    Status status = Queued;
    ProgressStats stats;        ///< Of the current or last run
    QString outputPath;         ///< Folder the last run wrote to, empty before that
    QString error;              ///< Why the task failed
    AudioProblems problems;     ///< Of a finished task
    quint64 outputBytes = 0;    ///< Size of a finished task's files, 0 if unknown

    /** @brief Running tasks cannot be changed or removed */
    bool isActive() const { return status == Running || status == Stopping; }
};

#endif // CONVERSIONTASK_H
