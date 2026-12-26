/*
 * DSD Nexus - Qt6 frontend for DSD audio conversion
 * Copyright (c) 2026 Alexander Wichers
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef DSDPARAMDIALOG_H
#define DSDPARAMDIALOG_H

#include <QDialog>
#include "pipeline/dsdpipeparameters.h"

class OutputOptionsWidget;
class QLabel;

/** @brief Edits the output settings of queued tasks */
class DsdParamDialog : public QDialog
{
    Q_OBJECT
public:
    explicit DsdParamDialog(QWidget *parent = nullptr);

    /**
     * @brief Show the settings of a task
     * @param taskCount Number of tasks that will get the new settings
     */
    void setParameters(const DsdPipeParameters &param, int taskCount);

    /** @brief The edited settings; everything about the source is empty */
    DsdPipeParameters parameters() const;

private:
    QLabel *m_lblSource;
    OutputOptionsWidget *m_options;
};

#endif // DSDPARAMDIALOG_H
