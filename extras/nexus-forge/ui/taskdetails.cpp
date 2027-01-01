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

#include "taskdetails.h"
#include "albumcover.h"
#include "fold.h"
#include "icons.h"
#include "pipeline/disccopy.h"
#include "services/formatting.h"
#include "slimbar.h"
#include "textblock.h"
#include "textline.h"

#include <QCheckBox>
#include <QDir>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QPushButton>
#include <QVBoxLayout>

namespace {

constexpr int COVER_SIZE = 56;

QString numberList(const QList<int> &numbers)
{
    QStringList texts;
    for (const int number : numbers)
        texts << QString::number(number);
    return texts.join(QStringLiteral(", "));
}

/** Names with their values, which stand out */
class Numbers
{
public:
    void add(const QString &name, const QString &value)
    {
        m_parts << QStringLiteral("%1 <b>%2</b>").arg(name.toHtmlEscaped(), value.toHtmlEscaped());
    }
    QString text() const { return m_parts.join(QStringLiteral(" &nbsp; &nbsp; ")); }

private:
    QStringList m_parts;
};

QWidget *createPart(QWidget *parent)
{
    auto *part = new QWidget(parent);
    auto *layout = new QVBoxLayout(part);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(8);
    return part;
}

} // namespace

TaskDetails::TaskDetails(QWidget *parent)
    : QScrollArea(parent)
{
    auto *content = new QWidget(this);
    auto *layout = new QVBoxLayout(content);
    layout->setContentsMargins(20, 14, 20, 14);
    layout->setSpacing(10);
    layout->addLayout(createHead());
    layout->addWidget(m_progress = createProgress());
    layout->addWidget(m_result = createResult());
    layout->addWidget(m_tracks = createTracks());
    layout->addStretch();

    setWidget(content);
    setWidgetResizable(true);
    setFrameShape(QFrame::NoFrame);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
}

QLayout *TaskDetails::createHead()
{
    m_cover = new AlbumCover(this);
    m_cover->setFixedSize(COVER_SIZE, COVER_SIZE);
    m_title = new TextLine(this);
    QFont bold = m_title->font();
    bold.setPointSizeF(bold.pointSizeF() * 1.1);
    bold.setWeight(QFont::DemiBold);
    m_title->setFont(bold);
    m_summary = new TextLine(this, Tone::Muted);
    m_state = new TextLine(this);
    m_state->setObjectName(QStringLiteral("taskState"));

    auto *texts = new QVBoxLayout();
    texts->setSpacing(1);
    texts->addWidget(m_title);
    texts->addWidget(m_summary);
    texts->addWidget(m_state);
    auto *layout = new QHBoxLayout();
    layout->setSpacing(14);
    layout->addWidget(m_cover, 0, Qt::AlignTop);
    layout->addLayout(texts, 1);
    return layout;
}

QWidget *TaskDetails::createProgress()
{
    QWidget *part = createPart(this);
    m_bar = new SlimBar(part);
    m_numbers = new QLabel(part);
    m_numbers->setObjectName(QStringLiteral("numbers"));
    m_numbers->setWordWrap(true);

    auto *work = new QWidget(part);
    m_workLayout = new QGridLayout(work);
    m_workLayout->setContentsMargins(0, 2, 0, 0);
    m_workLayout->setColumnStretch(1, 1);
    m_workLayout->setHorizontalSpacing(14);
    m_steps = new Fold(tr("Which step takes the time"), work, part);

    part->layout()->addWidget(m_bar);
    part->layout()->addWidget(m_numbers);
    part->layout()->addWidget(m_steps);
    return part;
}

QWidget *TaskDetails::createResult()
{
    QWidget *part = createPart(this);
    m_message = new TextBlock(part);
    m_message->setObjectName(QStringLiteral("result"));
    m_resultNumbers = new QLabel(part);
    m_resultNumbers->setWordWrap(true);
    m_path = new TextLine(part, Tone::Muted);
    m_path->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_retry = new QPushButton(Icons::icon(QStringLiteral("rotate-ccw")), tr("Retry"), part);
    m_retry->setObjectName(QStringLiteral("retry"));
    m_openFolder = new QPushButton(Icons::icon(QStringLiteral("folder-open")), tr("Open Folder"), part);
    connect(m_retry, &QPushButton::clicked, this, &TaskDetails::retryRequested);
    connect(m_openFolder, &QPushButton::clicked, this, &TaskDetails::openFolderRequested);

    auto *layout = static_cast<QVBoxLayout *>(part->layout());
    layout->addWidget(m_message);
    layout->addWidget(m_resultNumbers);
    layout->addWidget(m_path);
    layout->addWidget(m_retry, 0, Qt::AlignLeft);
    layout->addWidget(m_openFolder, 0, Qt::AlignLeft);
    return part;
}

QWidget *TaskDetails::createTracks()
{
    QWidget *part = createPart(this);
    auto *settings = new QPushButton(Icons::icon(QStringLiteral("sliders-horizontal")),
                                     tr("Output Settings..."), part);
    connect(settings, &QPushButton::clicked, this, &TaskDetails::settingsRequested);
    m_trackLayout = new QGridLayout();
    m_trackLayout->setHorizontalSpacing(24);
    m_trackLayout->setColumnStretch(0, 1);
    m_trackLayout->setColumnStretch(1, 1);

    auto *layout = static_cast<QVBoxLayout *>(part->layout());
    layout->addWidget(settings, 0, Qt::AlignLeft);
    layout->addLayout(m_trackLayout);
    return part;
}

void TaskDetails::showTask(const ConversionTask &task)
{
    const AreaInfo *area = task.param.area();
    QStringList summary;
    if (!task.param.disc.artist.isEmpty())
        summary << task.param.disc.artist;
    if (area)
        summary << area->name();
    summary << task.param.formatSummary();

    m_cover->setDisc(task.param.disc);
    m_title->setText(task.title());
    m_summary->setText(summary.join(QStringLiteral(" · ")));
    showState(task);

    m_progress->setVisible(task.isActive());
    m_result->setVisible(task.hasEnded());
    m_tracks->setVisible(task.status == ConversionTask::Queued);
    if (task.isActive())
        showWork(task.stats.work());
    else if (task.hasEnded())
        showResult(task);
    else
        showTracks(task);
}

void TaskDetails::showState(const ConversionTask &task)
{
    switch (task.status) {
    case ConversionTask::Queued:
        m_state->setText(tr("Queued. You can still change its tracks."));
        m_state->setTone(Tone::Normal);
        return;
    case ConversionTask::Failed:
        m_state->setText(task.stateText());
        m_state->setTone(Tone::Bad);
        return;
    case ConversionTask::Finished:
        m_state->setText(task.stateText());
        m_state->setTone(task.hasProblems() ? Tone::Warning : Tone::Good);
        return;
    case ConversionTask::Stopping:
        m_state->setText(task.stateText());
        break;
    case ConversionTask::Running: {
        const ConversionProgress &progress = task.stats.progress();
        QString state = progress.track > 0
            ? tr("Track %1 of %2: %3").arg(progress.track).arg(progress.trackTotal).arg(progress.trackTitle)
            : tr("Reading the source...");
        if (task.param.copy && task.param.copy->isRunning())
            state = tr("%1 (the disc is still being copied)").arg(state);
        m_state->setText(state);
        break;
    }
    }
    m_state->setTone(Tone::Normal);

    Numbers numbers;
    if (task.stats.speed() > 0.0) {
        numbers.add(tr("Speed"), tr("%1 real time").arg(Formatting::timesRealTime(task.stats.speed())));
        numbers.add(tr("Reading"), Formatting::transferRate(task.stats.bytesPerSecond()));
    }
    numbers.add(tr("Elapsed"), Formatting::duration(task.stats.progress().elapsedMs / 1000.0));
    if (task.stats.secondsLeft() >= 0.0)
        numbers.add(tr("Left"), Formatting::duration(task.stats.secondsLeft()));
    m_numbers->setText(numbers.text());
    m_bar->setValue(static_cast<int>(task.stats.progress().totalPercent));
}

void TaskDetails::showWork(const QVector<ProgressStats::Work> &work)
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
        WorkRow row = {new QLabel(this), new SlimBar(this), new QLabel(this), new QLabel(this)};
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

void TaskDetails::showResult(const ConversionTask &task)
{
    const bool hasFailed = task.status == ConversionTask::Failed;
    m_retry->setVisible(hasFailed);
    m_resultNumbers->setVisible(!hasFailed);
    m_path->setVisible(!hasFailed);
    m_openFolder->setVisible(!hasFailed);
    if (hasFailed) {
        m_message->setText(task.error);
        m_message->show();
        return;
    }

    QStringList message;
    if (!task.problems.damaged.isEmpty()) {
        message << tr("Tracks with silent spots, where the source is damaged: %1")
                       .arg(numberList(task.problems.damaged));
    }
    if (!task.problems.loud.isEmpty()) {
        message << tr("Tracks that are too loud, so that their peaks were cut off: %1. "
                      "To avoid that, lower the volume by %2 dB.")
                       .arg(numberList(task.problems.loud),
                            QLocale().toString(task.problems.excessDb, 'f', 1));
    }
    m_message->setText(message.join(QLatin1Char('\n')));
    m_message->setVisible(!message.isEmpty());

    Numbers numbers;
    numbers.add(tr("Took"), Formatting::duration(task.stats.progress().elapsedMs / 1000.0));
    if (task.stats.averageSpeed() > 0.0) {
        numbers.add(tr("Average speed"),
                    tr("%1 real time").arg(Formatting::timesRealTime(task.stats.averageSpeed())));
    }
    if (task.outputBytes > 0)
        numbers.add(tr("Size"), Formatting::size(task.outputBytes));
    m_resultNumbers->setText(numbers.text());
    m_path->setText(QDir::toNativeSeparators(task.outputPath));
}

void TaskDetails::showTracks(const ConversionTask &task)
{
    const AreaInfo *area = task.param.area();
    const QVector<TrackInfo> tracks = area ? area->tracks : QVector<TrackInfo>();
    if (m_ticksTask != task.id) {
        m_ticksTask = task.id;
        qDeleteAll(m_ticks);
        m_ticks.clear();
        const int rows = static_cast<int>(tracks.size() + 1) / 2;
        for (const TrackInfo &track : tracks) {
            const QString title = tr("%1  %2").arg(track.number).arg(track.title);
            auto *tick = new QCheckBox(QString(title).replace(QLatin1Char('&'), QLatin1String("&&")), m_tracks);
            tick->setToolTip(title.toHtmlEscaped());
            tick->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
            connect(tick, &QCheckBox::clicked, this, [this, number = track.number](bool isChosen) {
                emit trackTicked(number, isChosen);
            });
            const int index = static_cast<int>(m_ticks.size());
            m_trackLayout->addWidget(tick, index % rows, index / rows);
            m_ticks << tick;
        }
    }
    for (int i = 0; i < m_ticks.size(); ++i)
        m_ticks.at(i)->setChecked(task.param.isTrackSelected(tracks.at(i).number));
}
