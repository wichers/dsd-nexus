/*
 * DSD Nexus - Qt6 frontend for DSD audio conversion
 * Copyright (c) 2026 Alexander Wichers
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef DETAILSPANEL_H
#define DETAILSPANEL_H

#include <QScrollArea>
#include <QVector>

#include "conversiontask.h"

class DiscInfoWidget;
class QGridLayout;
class QLabel;
class QProgressBar;
class QPushButton;

/**
 * @brief Everything about one task: its progress while it runs, else its disc
 *        information or its result
 */
class DetailsPanel : public QScrollArea
{
    Q_OBJECT
public:
    explicit DetailsPanel(QWidget *parent = nullptr);

    /** @param task The task to show, or nullptr. Not kept. */
    void showTask(const ConversionTask *task);

signals:
    void retryRequested();
    void openFolderRequested();

private:
    struct WorkRow {
        QLabel *name;
        QProgressBar *share;
        QLabel *percent;
        QLabel *speed;
    };

    QLabel *m_lblState;
    QWidget *m_progress;        ///< Only for a running task
    QLabel *m_lblTrack;
    QProgressBar *m_trackBar;
    QProgressBar *m_totalBar;
    QLabel *m_lblSpeed;
    QGridLayout *m_workLayout;
    QVector<WorkRow> m_workRows;
    QLabel *m_lblResult;        ///< Only for a finished or failed task
    QPushButton *m_btnRetry;
    QPushButton *m_btnOpenFolder;
    DiscInfoWidget *m_disc;     ///< For a task that is not running
    QString m_shownDisc;        ///< Source and title of the disc in m_disc
    QLabel *m_lblOutput;

    QWidget *createProgress();
    void showProgress(const ProgressStats &stats);
    void showWork(const QVector<ProgressStats::Work> &work);
    void showResult(const ConversionTask &task);
};

#endif // DETAILSPANEL_H
