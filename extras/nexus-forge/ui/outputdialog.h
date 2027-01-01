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

#ifndef UI_OUTPUTDIALOG_H
#define UI_OUTPUTDIALOG_H

#include <QDialog>

#include "pipeline/dsdpipeparameters.h"

class OutputOptionsWidget;
class QPushButton;
class TextLine;

/** @brief Edits how albums, or tasks in the queue, are converted */
class OutputDialog : public QDialog
{
    Q_OBJECT

public:
    /**
     * @brief For the albums that are added from now on, which it saves when it is accepted
     * @param example A task whose names are shown as an example; it can be empty
     */
    explicit OutputDialog(const DsdPipeParameters &example, QWidget *parent = nullptr);
    /**
     * @param name Of what the settings are for, in the title
     * @param task Has the settings now
     */
    OutputDialog(const QString &name, const DsdPipeParameters &task, QWidget *parent = nullptr);

    /** @brief The settings; everything about the source is empty */
    DsdPipeParameters parameters() const;

private:
    void setUp(const QString &explanation);
    void showProblem();
    void fitHeight();

    OutputOptionsWidget *m_options;
    TextLine *m_problem;
    QPushButton *m_ok;
};

#endif // UI_OUTPUTDIALOG_H
