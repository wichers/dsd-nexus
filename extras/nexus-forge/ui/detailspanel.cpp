/*
 * DSD Nexus - Qt6 frontend for DSD audio conversion
 * Copyright (c) 2026 Alexander Wichers
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "detailspanel.h"
#include "discinfowidget.h"
#include "pipeline/disccopy.h"
#include "services/formatting.h"

#include <QDir>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QVBoxLayout>

namespace {

QLabel *createText(QWidget *parent)
{
    auto *label = new QLabel(parent);
    label->setTextFormat(Qt::PlainText); /* texts come from the disc */
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    label->setWordWrap(true);
    return label;
}

QString separated(const QStringList &parts)
{
    return parts.join(QStringLiteral("   \u00b7   "));
}

QString stateText(const ConversionTask &task)
{
    switch (task.status) {
    case ConversionTask::Queued:    return DetailsPanel::tr("Queued");
    case ConversionTask::Running:
        return task.param.copy && task.param.copy->isRunning()
                   ? DetailsPanel::tr("Converting while the disc is being copied")
                   : DetailsPanel::tr("Converting");
    case ConversionTask::Stopping:  return DetailsPanel::tr("Stopping...");
    case ConversionTask::Finished:  return DetailsPanel::tr("Finished");
    case ConversionTask::Failed:    return DetailsPanel::tr("Failed");
    }
    return QString();
}

} // namespace

DetailsPanel::DetailsPanel(QWidget *parent)
    : QScrollArea(parent)
    , m_lblState(createText(this))
    , m_progress(createProgress())
    , m_lblResult(createText(this))
    , m_btnRetry(new QPushButton(tr("Retry"), this))
    , m_btnOpenFolder(new QPushButton(tr("Open Folder"), this))
    , m_disc(new DiscInfoWidget(true, this))
    , m_lblOutput(createText(this))
{
    QFont bold = m_lblState->font();
    bold.setBold(true);
    m_lblState->setFont(bold);
    m_lblOutput->setForegroundRole(QPalette::PlaceholderText);

    connect(m_btnRetry, &QPushButton::clicked, this, &DetailsPanel::retryRequested);
    connect(m_btnOpenFolder, &QPushButton::clicked, this, &DetailsPanel::openFolderRequested);

    auto *header = new QHBoxLayout();
    header->addWidget(m_lblState, 1);
    header->addWidget(m_btnRetry);
    header->addWidget(m_btnOpenFolder);

    auto *content = new QWidget(this);
    auto *layout = new QVBoxLayout(content);
    layout->addLayout(header);
    layout->addWidget(m_progress);
    layout->addWidget(m_lblResult);
    layout->addWidget(m_disc);
    layout->addWidget(m_lblOutput);
    layout->addStretch();

    setWidget(content);
    setWidgetResizable(true);
    showTask(nullptr);
}

QWidget *DetailsPanel::createProgress()
{
    auto *widget = new QWidget(this);
    m_lblTrack = createText(widget);
    m_trackBar = new QProgressBar(widget);
    m_totalBar = new QProgressBar(widget);
    m_lblSpeed = createText(widget);

    auto *bars = new QGridLayout();
    bars->addWidget(new QLabel(tr("Track"), widget), 0, 0);
    bars->addWidget(m_trackBar, 0, 1);
    bars->addWidget(new QLabel(tr("Album"), widget), 1, 0);
    bars->addWidget(m_totalBar, 1, 1);

    m_workLayout = new QGridLayout();
    m_workLayout->setColumnStretch(1, 1);
    m_workLayout->setHorizontalSpacing(12);

    auto *layout = new QVBoxLayout(widget);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(m_lblTrack);
    layout->addLayout(bars);
    layout->addWidget(m_lblSpeed);
    layout->addSpacing(6);
    layout->addLayout(m_workLayout);
    return widget;
}

void DetailsPanel::showTask(const ConversionTask *task)
{
    const bool active = task && task->isActive();
    const bool ended = task && (task->status == ConversionTask::Finished
                                || task->status == ConversionTask::Failed);

    m_progress->setVisible(active);
    m_lblResult->setVisible(ended);
    m_btnRetry->setVisible(task && task->status == ConversionTask::Failed);
    m_btnOpenFolder->setVisible(task && task->status == ConversionTask::Finished);
    m_disc->setVisible(task && !active);
    m_lblOutput->setVisible(task && !active);

    if (!task) {
        m_lblState->setText(tr("Add files, or drop files and folders on the list. The details of "
                               "the selected or running task appear here."));
        m_shownDisc.clear();
        return;
    }

    QStringList state{stateText(*task)};
    if (active) {
        state << (task->param.disc.artist.isEmpty()
                      ? task->param.disc.title
                      : tr("%1 - %2").arg(task->param.disc.artist, task->param.disc.title));
        m_lblState->setText(separated(state));
        showProgress(task->stats);
        m_shownDisc.clear();
        return;
    }
    m_lblState->setText(separated(state));
    if (ended)
        showResult(*task);

    /* Not for every update of another task, which would drop a text selection */
    if (m_shownDisc != task->param.source) {
        m_disc->setInfo(task->param.disc);
        m_shownDisc = task->param.source;
    }
    const AreaInfo *area = task->param.area();
    m_lblOutput->setText(tr("%1 of %2 tracks (%3, %4) as %5, in %6")
                             .arg(task->param.selectedTrackCount())
                             .arg(area ? area->tracks.size() : 0)
                             .arg(area ? area->name() : QString(),
                                  Formatting::duration(task->param.selectedSeconds()),
                                  task->param.formatSummary(),
                                  QDir::toNativeSeparators(task->param.outputDir)));
}

void DetailsPanel::showProgress(const ProgressStats &stats)
{
    const ConversionProgress &progress = stats.progress();
    const bool started = (progress.track > 0);

    m_lblTrack->setText(started ? tr("Track %1 of %2: %3").arg(progress.track)
                                      .arg(progress.trackTotal).arg(progress.trackTitle)
                                : tr("Reading the source..."));
    m_trackBar->setValue(static_cast<int>(progress.trackPercent));
    m_totalBar->setValue(static_cast<int>(progress.totalPercent));

    QStringList speed;
    if (stats.speed() > 0.0) {
        speed << tr("Speed: %1 real time").arg(Formatting::timesRealTime(stats.speed()))
              << tr("Reading: %1").arg(Formatting::transferRate(stats.bytesPerSecond()));
    }
    speed << tr("Elapsed: %1").arg(Formatting::duration(progress.elapsedMs / 1000.0));
    if (stats.secondsLeft() >= 0.0)
        speed << tr("Left: %1").arg(Formatting::duration(stats.secondsLeft()));
    m_lblSpeed->setText(separated(speed));

    showWork(stats.work());
}

void DetailsPanel::showWork(const QVector<ProgressStats::Work> &work)
{
    while (m_workRows.size() > work.size()) {
        const WorkRow row = m_workRows.takeLast();
        delete row.name;
        delete row.share;
        delete row.percent;
        delete row.speed;
    }
    while (m_workRows.size() < work.size()) {
        const int index = static_cast<int>(m_workRows.size());
        WorkRow row = {new QLabel(this), new QProgressBar(this), new QLabel(this),
                       new QLabel(this)};
        row.share->setTextVisible(false);
        row.share->setMaximumHeight(row.name->sizeHint().height() * 2 / 3 + 4);
        row.share->setToolTip(tr("Part of the conversion time that this step takes"));
        row.speed->setToolTip(tr("Speed of this step on its own, in times real time"));
        row.percent->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        row.speed->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        m_workLayout->addWidget(row.name, index, 0);
        m_workLayout->addWidget(row.share, index, 1);
        m_workLayout->addWidget(row.percent, index, 2);
        m_workLayout->addWidget(row.speed, index, 3);
        m_workRows.append(row);
    }
    for (int i = 0; i < work.size(); ++i) {
        const WorkRow &row = m_workRows.at(i);
        const int percent = qRound(work.at(i).share * 100.0);
        row.name->setText(work.at(i).name);
        row.share->setValue(percent);
        row.percent->setText(QStringLiteral("%1%").arg(percent));
        row.speed->setText(work.at(i).speed > 0.0 ? Formatting::timesRealTime(work.at(i).speed)
                                                  : QString());
    }
}

void DetailsPanel::showResult(const ConversionTask &task)
{
    if (task.status == ConversionTask::Failed) {
        m_lblResult->setText(task.error);
        return;
    }

    QStringList result;
    result << tr("Took %1").arg(Formatting::duration(task.stats.progress().elapsedMs / 1000.0));
    if (task.stats.averageSpeed() > 0.0) {
        result << tr("Average speed: %1 real time")
                      .arg(Formatting::timesRealTime(task.stats.averageSpeed()));
    }
    if (task.outputBytes > 0)
        result << tr("Size: %1").arg(Formatting::size(task.outputBytes));
    QStringList lines{separated(result), QDir::toNativeSeparators(task.outputPath)};
    if (!task.damagedTracks.isEmpty()) {
        QStringList numbers;
        for (const int number : task.damagedTracks)
            numbers << QString::number(number);
        lines.prepend(tr("Tracks with silent spots, where the source is damaged: %1")
                          .arg(numbers.join(QStringLiteral(", "))));
    }
    m_lblResult->setText(lines.join(QLatin1Char('\n')));
}
