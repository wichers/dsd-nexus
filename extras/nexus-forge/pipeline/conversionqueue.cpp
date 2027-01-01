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

#include "conversionqueue.h"
#include "discsource.h"
#include "services/applog.h"
#include "services/formatting.h"

#include <QDirIterator>
#include <QMimeData>

#include <algorithm>

namespace {

const QString MIME_TYPE = QStringLiteral("application/x-nexus-forge-tasks");

/** How much there is to convert; multichannel audio takes longer than stereo */
double workOf(const ConversionTask &task)
{
    const AreaInfo *area = task.param.area();
    return task.param.selectedSeconds() * (area ? area->channels : 1);
}

quint64 sizeOf(const QString &folder)
{
    quint64 size = 0;
    QDirIterator it(folder, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        size += static_cast<quint64>(it.fileInfo().size());
    }
    return size;
}

QString trackText(const DsdPipeParameters &param)
{
    const AreaInfo *area = param.area();
    if (!area)
        return QString();
    const int chosen = param.selectedTrackCount();
    const QString count = chosen == area->tracks.size()
        ? QString::number(chosen)
        : ConversionQueue::tr("%1 of %2").arg(chosen).arg(area->tracks.size());
    return param.disc.areas.size() > 1 ? ConversionQueue::tr("%1, %2").arg(count, area->name()) : count;
}

} // namespace

/* === ConversionTask === */

QString ConversionTask::title() const
{
    return param.disc.title.isEmpty() ? DiscSource::name(param.source) : param.disc.title;
}

bool ConversionTask::converts(const QString &source, const DiscInfo &disc) const
{
    return param.source == source && param.disc.isSameDisc(disc);
}

QString ConversionTask::stateText() const
{
    switch (status) {
    case Queued:
        return ConversionQueue::tr("Queued");
    case Stopping:
        return ConversionQueue::tr("Stopping...");
    case Failed:
        return ConversionQueue::tr("Failed");
    case Finished:
        if (!problems.damaged.isEmpty())
            return ConversionQueue::tr("Finished, silent spots");
        return problems.loud.isEmpty() ? ConversionQueue::tr("Finished")
                                       : ConversionQueue::tr("Finished, too loud");
    case Running:
        break;
    }
    const QString percent = QStringLiteral("%1%").arg(static_cast<int>(stats.progress().totalPercent));
    return stats.secondsLeft() < 0.0
               ? percent
               : ConversionQueue::tr("%1 · %2 left").arg(percent,
                                                         Formatting::duration(stats.secondsLeft()));
}

/* === ConversionQueue === */

ConversionQueue::ConversionQueue(QObject *parent)
    : QAbstractTableModel(parent)
{
    connect(&m_converter, &DsdConverter::outputDirChosen, this, [this](const QString &path) {
        task(runningRow()).outputPath = path;
    });
    connect(&m_converter, &DsdConverter::progressUpdated, this, &ConversionQueue::setProgress);
    connect(&m_converter, &DsdConverter::finished, this, &ConversionQueue::finishTask);
}

ConversionQueue::~ConversionQueue() = default;

int ConversionQueue::countOf(ConversionTask::Status status) const
{
    return static_cast<int>(std::count_if(m_tasks.begin(), m_tasks.end(), [status](const auto &each) {
        return each->status == status;
    }));
}

int ConversionQueue::endedCount() const
{
    return countOf(ConversionTask::Finished) + countOf(ConversionTask::Failed);
}

int ConversionQueue::runningRow() const
{
    for (int row = 0; row < count(); ++row) {
        if (at(row).id == m_runningId)
            return row;
    }
    return -1;
}

const ConversionTask *ConversionQueue::running() const
{
    const int row = runningRow();
    return row >= 0 ? &at(row) : nullptr;
}

bool ConversionQueue::isPending(const DsdPipeParameters &param) const
{
    return std::any_of(m_tasks.begin(), m_tasks.end(), [&param](const auto &each) {
        return !each->hasEnded() && each->converts(param.source, param.disc)
            && each->param.channelType == param.channelType;
    });
}

ConversionQueue::Progress ConversionQueue::progress() const
{
    Progress result;
    double done = 0.0;
    double total = 0.0;
    for (const auto &each : m_tasks) {
        if (each->hasEnded() && !each->isOfThisRun)
            continue;
        const double work = workOf(*each);
        total += work;
        ++result.total;
        if (each->hasEnded()) {
            ++result.position;
            done += work;
        } else if (each->isActive()) {
            done += work * each->stats.progress().totalPercent / 100.0;
        }
    }
    if (total > 0.0)
        result.percent = done / total * 100.0;

    if (const ConversionTask *now = running()) {
        ++result.position;
        const AreaInfo *area = now->param.area();
        const double workPerSecond = now->stats.speed() * (area ? area->channels : 1);
        if (workPerSecond > 0.0)
            result.secondsLeft = (total - done) / workPerSecond;
    }
    return result;
}

QString ConversionQueue::progressText() const
{
    if (isBusy()) {
        const Progress now = progress();
        const QString position = tr("%1 of %2").arg(now.position).arg(now.total);
        return now.secondsLeft < 0.0 ? position
                                     : tr("%1 · %2 left").arg(position, Formatting::duration(now.secondsLeft));
    }
    if (count() == 0)
        return tr("Empty");
    const QString tasks = count() == 1 ? tr("1 task") : tr("%1 tasks").arg(count());
    return endedCount() > 0 ? tr("%1, %2 ended").arg(tasks).arg(endedCount()) : tasks;
}

QString ConversionQueue::summary() const
{
    QStringList parts;
    const auto add = [&parts](const QString &text, int number) {
        if (number > 0)
            parts << text.arg(number);
    };
    const auto countProblems = [this](QList<int> AudioProblems::*tracks) {
        return static_cast<int>(std::count_if(m_tasks.begin(), m_tasks.end(), [&](const auto &each) {
            return each->status == ConversionTask::Finished && !(each->problems.*tracks).isEmpty();
        }));
    };
    add(tr("%1 queued"), countOf(ConversionTask::Queued));
    add(tr("%1 finished"), countOf(ConversionTask::Finished));
    add(tr("%1 failed"), countOf(ConversionTask::Failed));
    add(tr("%1 with silent spots"), countProblems(&AudioProblems::damaged));
    add(tr("%1 too loud"), countProblems(&AudioProblems::loud));
    return parts.join(QStringLiteral(", "));
}

/* === Running === */

void ConversionQueue::add(const QList<DsdPipeParameters> &tasks)
{
    if (tasks.isEmpty())
        return;
    beginInsertRows({}, count(), count() + static_cast<int>(tasks.size()) - 1);
    for (const DsdPipeParameters &param : tasks) {
        auto added = std::make_unique<ConversionTask>();
        added->id = ++m_lastId;
        added->param = param;
        m_tasks.push_back(std::move(added));
    }
    endInsertRows();
}

void ConversionQueue::start()
{
    if (isBusy() || countOf(ConversionTask::Queued) == 0)
        return;
    for (const auto &each : m_tasks)
        each->isOfThisRun = false;
    if (startNext())
        emit started();
}

bool ConversionQueue::startNext()
{
    for (int row = 0; row < count(); ++row) {
        ConversionTask &next = task(row);
        if (next.status != ConversionTask::Queued)
            continue;
        m_runningId = next.id;
        next.status = ConversionTask::Running;
        next.stats.reset();
        next.outputPath.clear();
        next.outputBytes = 0;
        if (DiscSource::isDisc(next.param.source))
            emit sourceNeeded(next.param.source);
        m_converter.start(next.param);
        notify(row);
        return true;
    }
    return false;
}

void ConversionQueue::stop()
{
    const int row = runningRow();
    if (row < 0)
        return;
    task(row).status = ConversionTask::Stopping;
    m_converter.cancel();
    notify(row);
}

void ConversionQueue::setProgress(const ConversionProgress &progress)
{
    const int row = runningRow();
    task(row).stats.update(progress);
    notify(row);
}

void ConversionQueue::finishTask(DsdConverter::Result result, const QString &error,
                                 const AudioProblems &problems)
{
    const int row = runningRow();
    ConversionTask &ended = task(row);
    /* A task that ends just before it would stop keeps its result */
    const bool isStopping = (ended.status == ConversionTask::Stopping);
    m_runningId = 0;

    switch (result) {
    case DsdConverter::Succeeded:
        ended.status = ConversionTask::Finished;
        ended.problems = problems;
        /* Without a folder of its own, other files are counted too */
        if (ended.outputPath != ended.param.outputDir)
            ended.outputBytes = sizeOf(ended.outputPath);
        break;
    case DsdConverter::Failed:
        ended.status = ConversionTask::Failed;
        ended.error = error;
        AppLog::error(QStringLiteral("%1: %2").arg(ended.param.source, error));
        break;
    case DsdConverter::Cancelled:
        ended.status = ConversionTask::Queued;
        ended.stats.reset();
        break;
    }
    ended.isOfThisRun = ended.hasEnded();
    notify(row);

    if (isStopping || !startNext())
        emit stopped(isStopping);
}

void ConversionQueue::retry(const QList<int> &rows)
{
    for (const int row : rows) {
        ConversionTask &again = task(row);
        if (!again.hasEnded())
            continue;
        again.status = ConversionTask::Queued;
        again.error.clear();
        again.problems = AudioProblems();
        notify(row);
    }
    start();
}

void ConversionQueue::retryFailed()
{
    QList<int> rows;
    for (int row = 0; row < count(); ++row) {
        if (at(row).status == ConversionTask::Failed)
            rows << row;
    }
    retry(rows);
}

/* === Changing tasks === */

template<typename Predicate>
void ConversionQueue::removeIf(Predicate predicate)
{
    for (int row = count() - 1; row >= 0; --row) {
        if (at(row).isActive() || !predicate(row))
            continue;
        beginRemoveRows({}, row, row);
        m_tasks.erase(m_tasks.begin() + row);
        endRemoveRows();
    }
}

void ConversionQueue::remove(const QList<int> &rows)
{
    removeIf([&rows](int row) { return rows.contains(row); });
}

void ConversionQueue::removeFinished()
{
    removeIf([this](int row) { return at(row).status == ConversionTask::Finished; });
}

void ConversionQueue::clear()
{
    removeIf([](int) { return true; });
}

template<typename Change>
bool ConversionQueue::changeTasks(const QList<int> &rows, Change change)
{
    bool areAll = true;
    for (const int row : rows) {
        if (at(row).isActive()) {
            areAll = false;
            continue;
        }
        change(task(row).param);
        notify(row);
    }
    return areAll;
}

bool ConversionQueue::setSettings(const QList<int> &rows, const DsdPipeParameters &settings)
{
    return changeTasks(rows, [&](DsdPipeParameters &param) { param.copyConfigurationFrom(settings); });
}

bool ConversionQueue::setOutputFolder(const QList<int> &rows, const QString &folder)
{
    return changeTasks(rows, [&](DsdPipeParameters &param) { param.outputDir = folder; });
}

void ConversionQueue::setTrackChosen(int row, int number, bool isChosen)
{
    ConversionTask &changed = task(row);
    const AreaInfo *area = changed.param.area();
    if (changed.status != ConversionTask::Queued || !area)
        return;
    QStringList numbers;
    for (const TrackInfo &track : area->tracks) {
        if (track.number == number ? isChosen : changed.param.isTrackSelected(track.number))
            numbers << QString::number(track.number);
    }
    if (!numbers.isEmpty()) {
        changed.param.trackSpec = numbers.size() == area->tracks.size()
            ? QStringLiteral("all") : numbers.join(QLatin1Char(','));
    }
    notify(row);
}

/* === Model === */

void ConversionQueue::notify(int row)
{
    emit dataChanged(index(row, 0), index(row, ColumnCount - 1));
}

int ConversionQueue::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : count();
}

int ConversionQueue::columnCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : ColumnCount;
}

QVariant ConversionQueue::data(const QModelIndex &index, int role) const
{
    if (!index.isValid())
        return QVariant();
    const ConversionTask &shown = at(index.row());
    if (role == Qt::ToolTipRole) {
        return index.column() == ProgressColumn && !shown.error.isEmpty()
                   ? shown.error : QDir::toNativeSeparators(shown.param.source);
    }
    if (role != Qt::DisplayRole)
        return QVariant();
    switch (index.column()) {
    case AlbumColumn:    return shown.title();
    case ArtistColumn:   return shown.param.disc.artist;
    case TracksColumn:   return trackText(shown.param);
    case FormatsColumn:  return shown.param.formatSummary();
    case ProgressColumn: return shown.stateText();
    default:             return QVariant();
    }
}

QVariant ConversionQueue::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole)
        return QVariant();
    switch (section) {
    case AlbumColumn:    return tr("Album");
    case ArtistColumn:   return tr("Artist");
    case TracksColumn:   return tr("Tracks");
    case FormatsColumn:  return tr("Formats");
    case ProgressColumn: return tr("Progress");
    default:             return QVariant();
    }
}

Qt::ItemFlags ConversionQueue::flags(const QModelIndex &index) const
{
    /* Tasks are dropped between others, not on them */
    return index.isValid() ? Qt::ItemIsSelectable | Qt::ItemIsEnabled | Qt::ItemIsDragEnabled
                                 | Qt::ItemNeverHasChildren
                           : Qt::ItemIsDropEnabled;
}

QStringList ConversionQueue::mimeTypes() const
{
    return {MIME_TYPE};
}

QMimeData *ConversionQueue::mimeData(const QModelIndexList &indexes) const
{
    QList<int> rows;
    for (const QModelIndex &index : indexes) {
        if (index.column() == 0)
            rows << index.row();
    }
    std::sort(rows.begin(), rows.end());
    QByteArrayList ids;
    for (const int row : std::as_const(rows))
        ids << QByteArray::number(at(row).id);
    auto *data = new QMimeData;
    data->setData(MIME_TYPE, ids.join(' '));
    return data;
}

bool ConversionQueue::dropMimeData(const QMimeData *data, Qt::DropAction action, int row,
                                   int /*column*/, const QModelIndex &parent)
{
    if (action != Qt::MoveAction || !data->hasFormat(MIME_TYPE) || parent.isValid())
        return false;
    QList<int> ids;
    const QByteArrayList words = data->data(MIME_TYPE).split(' ');
    for (const QByteArray &word : words)
        ids << word.toInt();
    move(ids, row < 0 ? count() : row);
    return false;
}

/** Put tasks before the one that is at this row now */
void ConversionQueue::move(const QList<int> &ids, int row)
{
    for (const int id : ids) {
        const auto from = std::find_if(m_tasks.begin(), m_tasks.end(),
                                       [id](const auto &each) { return each->id == id; });
        if (from == m_tasks.end())
            continue;
        const int source = static_cast<int>(from - m_tasks.begin());
        if (beginMoveRows({}, source, source, {}, row)) {
            const auto target = m_tasks.begin() + row;
            if (source < row)
                std::rotate(from, from + 1, target);
            else
                std::rotate(target, from, from + 1);
            endMoveRows();
        }
        /* The next one follows it */
        row = source < row ? row : row + 1;
    }
}
