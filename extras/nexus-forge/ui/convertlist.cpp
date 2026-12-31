/*
 * DSD Nexus - Qt6 frontend for DSD audio conversion
 * Copyright (c) 2026 Alexander Wichers
 *
 * Based on MystiQ by Maikel Llamaret Heredia (GPLv3)
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#include "convertlist.h"
#include "convertlistdelegate.h"
#include "dsdparamdialog.h"
#include "pipeline/disccopy.h"
#include "pipeline/discsource.h"
#include "services/constants.h"
#include "services/formatting.h"

#include <QDesktopServices>
#include <QDirIterator>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QHeaderView>
#include <QKeyEvent>
#include <QMenu>
#include <QMimeData>
#include <QSettings>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>

/* Columns of the task list. New ones go before NUM_COLUMNS, with a title in
 * the constructor and a value in updateTask(). */
enum ConvertListColumns
{
    COL_SOURCE,
    COL_ALBUM,
    COL_ARTIST,
    COL_TRACKS,
    COL_FORMATS,
    COL_OUTPUT_DIR,
    COL_PROGRESS,
    NUM_COLUMNS
};

/** Handles files that are dropped on the list and its Delete key; dragging tasks
 *  to another place is left to the list itself */
class ConvertList::ListEventFilter : public QObject
{
public:
    explicit ListEventFilter(ConvertList *parent) : QObject(parent), m_parent(parent) { }

    bool eventFilter(QObject * /*object*/, QEvent *event) override
    {
        switch (event->type()) {
        case QEvent::KeyPress:
            if (static_cast<QKeyEvent *>(event)->key() == Qt::Key_Delete) {
                m_parent->removeSelectedItems();
                return true;
            }
            return false;
        case QEvent::DragEnter:
        case QEvent::DragMove:
        case QEvent::Drop: {
            auto *drop = static_cast<QDropEvent *>(event);
            if (!drop->mimeData()->hasUrls())
                return false;
            drop->acceptProposedAction();
            if (event->type() == QEvent::Drop)
                emitFiles(drop->mimeData()->urls());
            return true;
        }
        default:
            return false;
        }
    }

private:
    ConvertList *m_parent;

    void emitFiles(const QList<QUrl> &urls)
    {
        QStringList files;
        for (const QUrl &url : urls) {
            if (url.isLocalFile())
                files << url.toLocalFile();
        }
        /* Later, because a dialog must not open during the drop */
        if (!files.isEmpty()) {
            QMetaObject::invokeMethod(m_parent, [list = m_parent, files]() {
                emit list->filesDropped(files);
            }, Qt::QueuedConnection);
        }
    }
};

namespace {

quint64 folderSize(const QString &path)
{
    quint64 size = 0;
    QDirIterator it(path, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        size += static_cast<quint64>(it.fileInfo().size());
    }
    return size;
}

QString trackSummary(const DsdPipeParameters &param)
{
    const AreaInfo *area = param.area();
    if (!area)
        return QString();
    const int selected = param.selectedTrackCount();
    const int total = static_cast<int>(area->tracks.size());
    const QString tracks = selected == total
                               ? QString::number(total)
                               : ConvertList::tr("%1 of %2").arg(selected).arg(total);
    return param.disc.areas.size() > 1 ? ConvertList::tr("%1, %2").arg(tracks, area->name())
                                       : tracks;
}

} // namespace

ConvertList::ConvertList(QWidget *parent) :
    QWidget(parent),
    m_list(new QTreeWidget(this)),
    m_converter(new DsdConverter(this)),
    m_running(nullptr),
    m_busy(false)
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(m_list);

    m_list->setHeaderLabels({tr("Source"), tr("Album"), tr("Artist"), tr("Tracks"),
                             tr("Output Formats"), tr("Output Directory"), tr("Progress")});
    m_list->setRootIsDecorated(false);
    m_list->setUniformRowHeights(true);
    m_list->setAlternatingRowColors(true);
    m_list->setItemDelegate(new ConvertListDelegate(COL_PROGRESS, this));
    m_list->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_list->setContextMenuPolicy(Qt::CustomContextMenu);
    m_list->setDragDropMode(QAbstractItemView::InternalMove);

    auto *filter = new ListEventFilter(this);
    m_list->installEventFilter(filter);
    m_list->viewport()->installEventFilter(filter);

    connect(m_converter, &DsdConverter::finished, this, &ConvertList::slotFinished);
    connect(m_converter, &DsdConverter::progressUpdated, this, &ConvertList::slotProgress);
    connect(m_converter, &DsdConverter::outputDirChosen, this, [this](const QString &path) {
        if (m_running)
            m_running->outputPath = path;
    });
    connect(m_list, &QTreeWidget::itemSelectionChanged, this, &ConvertList::itemSelectionChanged);
    connect(m_list, &QTreeWidget::doubleClicked, this, &ConvertList::slotDoubleClick);
    connect(m_list, &QWidget::customContextMenuRequested,
            this, &ConvertList::customContextMenuRequested);

    QHeaderView *header = m_list->header();
    header->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(header, &QWidget::customContextMenuRequested,
            this, &ConvertList::slotHeaderContextMenu);

    /* A stored state only fits the same number of columns */
    QSettings settings;
    if (settings.value("convertlist/column_count").toInt() == NUM_COLUMNS)
        header->restoreState(settings.value("convertlist/header_state").toByteArray());
    else
        restoreColumns();

    showBackgroundImage(true);
}

ConvertList::~ConvertList()
{
    QSettings settings;
    settings.setValue("convertlist/header_state", m_list->header()->saveState());
    settings.setValue("convertlist/column_count", NUM_COLUMNS);

    m_list->disconnect(this);
    delete m_converter; /* uses the running task */
    m_converter = nullptr;
    qDeleteAll(tasks());
}

/* === Tasks === */

void ConvertList::addTasks(const QList<DsdPipeParameters> &paramList)
{
    for (const DsdPipeParameters &param : paramList)
        addTask(param);
    if (paramList.isEmpty())
        return;

    showBackgroundImage(false);
    emit tasksChanged();
    if (QSettings().value("options/auto_start_conversion",
                          Constants::getBool("AutoStartConversion")).toBool())
        start();
}

void ConvertList::addTask(const DsdPipeParameters &param)
{
    auto *item = new QTreeWidgetItem(m_list);
    auto *task = new ConversionTask;
    task->param = param;
    task->item = item;

    item->setData(0, Qt::UserRole, QVariant::fromValue(reinterpret_cast<quintptr>(task)));
    item->setFlags(item->flags() & ~Qt::ItemIsDropEnabled); /* drop between tasks only */
    updateTask(task);
}

ConversionTask *ConvertList::taskOf(const QTreeWidgetItem *item)
{
    return reinterpret_cast<ConversionTask *>(item->data(0, Qt::UserRole).value<quintptr>());
}

QList<ConversionTask *> ConvertList::tasks() const
{
    QList<ConversionTask *> list;
    for (int i = 0; i < m_list->topLevelItemCount(); ++i)
        list << taskOf(m_list->topLevelItem(i));
    return list;
}

QList<ConversionTask *> ConvertList::changeableTasks() const
{
    QList<ConversionTask *> list;
    const QList<QTreeWidgetItem *> selected = m_list->selectedItems();
    for (const QTreeWidgetItem *item : selected) {
        if (!taskOf(item)->isActive())
            list << taskOf(item);
    }
    return list;
}

int ConvertList::count() const
{
    return m_list->topLevelItemCount();
}

int ConvertList::countWithStatus(ConversionTask::Status status) const
{
    int count = 0;
    const QList<ConversionTask *> all = tasks();
    for (const ConversionTask *task : all)
        count += (task->status == status);
    return count;
}

int ConvertList::damagedCount() const
{
    int count = 0;
    const QList<ConversionTask *> all = tasks();
    for (const ConversionTask *task : all)
        count += !task->problems.damaged.isEmpty();
    return count;
}

int ConvertList::loudCount() const
{
    int count = 0;
    const QList<ConversionTask *> all = tasks();
    for (const ConversionTask *task : all)
        count += !task->problems.loud.isEmpty();
    return count;
}

int ConvertList::selectedCount() const
{
    return static_cast<int>(m_list->selectedItems().size());
}

bool ConvertList::canChangeSelection() const
{
    return !changeableTasks().isEmpty();
}

const ConversionTask *ConvertList::currentTask() const
{
    const QList<QTreeWidgetItem *> selected = m_list->selectedItems();
    return selected.isEmpty() ? m_running : taskOf(selected.first());
}

ConvertList::QueueProgress ConvertList::queueProgress() const
{
    QueueProgress result;
    double total = 0.0;
    double done = 0.0;
    const QList<ConversionTask *> all = tasks();
    for (const ConversionTask *task : all) {
        const double seconds = task->param.selectedSeconds();
        if (task->status == ConversionTask::Failed)
            continue;
        total += seconds;
        if (task->status == ConversionTask::Finished)
            done += seconds;
        else if (task->isActive())
            done += seconds * task->stats.progress().totalPercent / 100.0;
    }
    if (total > 0.0)
        result.percent = done / total * 100.0;
    if (m_running && m_running->stats.speed() > 0.0)
        result.secondsLeft = (total - done) / m_running->stats.speed();
    result.elapsedMs = m_busy ? m_sessionTime.elapsed() : 0;
    return result;
}

/** Show the state of a task in its row */
void ConvertList::updateTask(ConversionTask *task)
{
    const DsdPipeParameters &param = task->param;
    QTreeWidgetItem *item = task->item;

    item->setText(COL_SOURCE, DiscSource::name(param.source));
    item->setText(COL_ALBUM, param.disc.title);
    item->setText(COL_ARTIST, param.disc.artist);
    item->setText(COL_TRACKS, trackSummary(param));
    item->setText(COL_FORMATS, param.formatSummary());
    item->setText(COL_OUTPUT_DIR, param.outputDir);
    item->setToolTip(COL_SOURCE, param.source);
    item->setToolTip(COL_OUTPUT_DIR, param.outputDir);
    item->setToolTip(COL_PROGRESS, task->error);

    double percent = 0.0;
    QString text;
    switch (task->status) {
    case ConversionTask::Queued:
        text = tr("Queued");
        break;
    case ConversionTask::Running:
        percent = task->stats.progress().totalPercent;
        text = QStringLiteral("%1%").arg(static_cast<int>(percent));
        if (param.copy && param.copy->isRunning())
            text = tr("%1 \u00b7 disc is being copied").arg(text);
        else if (task->stats.secondsLeft() >= 0.0)
            text = tr("%1 \u00b7 %2 left").arg(text, Formatting::duration(task->stats.secondsLeft()));
        break;
    case ConversionTask::Stopping:
        percent = task->stats.progress().totalPercent;
        text = tr("Stopping...");
        break;
    case ConversionTask::Finished:
        percent = 100.0;
        text = tr("Finished");
        if (!task->problems.damaged.isEmpty())
            text += tr(", silent spots");
        if (!task->problems.loud.isEmpty())
            text += tr(", too loud");
        break;
    case ConversionTask::Failed:
        text = tr("Failed");
        break;
    }
    item->setData(COL_PROGRESS, ProgressValueRole, static_cast<int>(percent));
    item->setData(COL_PROGRESS, ProgressTextRole, text);
    /* Changing only the roles above does not make the view repaint */
    item->setText(COL_PROGRESS, text);
}

/* === Running === */

void ConvertList::start()
{
    if (m_busy || m_converter->isRunning())
        return;

    m_busy = true;
    m_sessionTime.start();
    if (startNextTask())
        emit started();
    else
        m_busy = false;
}

bool ConvertList::startNextTask()
{
    const QList<ConversionTask *> all = tasks();
    for (ConversionTask *task : all) {
        if (task->status != ConversionTask::Queued)
            continue;

        m_running = task;
        task->status = ConversionTask::Running;
        task->stats.reset();
        task->outputPath.clear();
        task->outputBytes = 0;
        m_converter->start(task->param);
        updateTask(task);
        emit tasksChanged();
        return true;
    }
    return false;
}

void ConvertList::stop()
{
    if (!m_running)
        return;
    m_running->status = ConversionTask::Stopping;
    m_converter->cancel();
    updateTask(m_running);
    emit tasksChanged();
}

void ConvertList::slotProgress(const ConversionProgress &progress)
{
    m_running->stats.update(progress);
    updateTask(m_running);
    emit tasksChanged();
}

void ConvertList::slotFinished(DsdConverter::Result result, const QString &errorMessage,
                               const AudioProblems &problems)
{
    ConversionTask *task = m_running;
    /* A task that finished or failed just before it would stop keeps its result */
    const bool stopping = (task->status == ConversionTask::Stopping);
    m_running = nullptr;

    switch (result) {
    case DsdConverter::Succeeded:
        task->status = ConversionTask::Finished;
        task->problems = problems;
        /* An album has a new folder of its own; the base folder also holds other files */
        if (task->outputPath != task->param.outputDir)
            task->outputBytes = folderSize(task->outputPath);
        break;
    case DsdConverter::Failed:
        task->status = ConversionTask::Failed;
        task->error = errorMessage;
        break;
    case DsdConverter::Cancelled:
        resetTask(task);
        break;
    }
    updateTask(task);

    if (stopping || !startNextTask())
        endSession(stopping);
}

void ConvertList::endSession(bool byUser)
{
    m_busy = false;
    emit tasksChanged();
    emit stopped(byUser);
}

void ConvertList::resetTask(ConversionTask *task)
{
    task->status = ConversionTask::Queued;
    task->error.clear();
    task->problems = AudioProblems();
    task->stats.reset();
    updateTask(task);
}

void ConvertList::retrySelectedItems()
{
    const QList<ConversionTask *> selected = changeableTasks();
    for (ConversionTask *task : selected)
        resetTask(task);
    emit tasksChanged();
    start();
}

void ConvertList::retryFailed()
{
    const QList<ConversionTask *> all = tasks();
    for (ConversionTask *task : all) {
        if (task->status == ConversionTask::Failed)
            resetTask(task);
    }
    emit tasksChanged();
    start();
}

/* === Editing === */

void ConvertList::removeItems(const QList<QTreeWidgetItem *> &items)
{
    for (QTreeWidgetItem *item : items) {
        ConversionTask *task = taskOf(item);
        if (task->isActive())
            continue;
        delete item; /* first, its removal can still ask for the current task */
        delete task;
    }
    showBackgroundImage(count() == 0);
    emit tasksChanged();
}

void ConvertList::removeSelectedItems()
{
    removeItems(m_list->selectedItems());
}

void ConvertList::removeCompletedItems()
{
    QList<QTreeWidgetItem *> items;
    const QList<ConversionTask *> all = tasks();
    for (const ConversionTask *task : all) {
        if (task->status == ConversionTask::Finished)
            items << task->item;
    }
    removeItems(items);
}

void ConvertList::clear()
{
    QList<QTreeWidgetItem *> items;
    const QList<ConversionTask *> all = tasks();
    for (const ConversionTask *task : all)
        items << task->item;
    removeItems(items);
}

void ConvertList::editSelectedParameters()
{
    const QList<ConversionTask *> selected = changeableTasks();
    if (selected.isEmpty())
        return;

    DsdParamDialog dialog(this);
    dialog.setParameters(selected.first()->param, static_cast<int>(selected.size()));
    if (dialog.exec() != QDialog::Accepted)
        return;

    /* The queue goes on while the dialog is open */
    const QList<ConversionTask *> changeable = changeableTasks();
    for (ConversionTask *task : changeable) {
        task->param.copyConfigurationFrom(dialog.parameters());
        updateTask(task);
    }
    emit tasksChanged();
}

void ConvertList::changeSelectedOutputDirectory()
{
    const QList<ConversionTask *> selected = changeableTasks();
    if (selected.isEmpty())
        return;

    const QString path = QFileDialog::getExistingDirectory(
        this, tr("Output Directory"), selected.first()->param.outputDir);
    if (path.isEmpty())
        return;

    const QList<ConversionTask *> changeable = changeableTasks();
    for (ConversionTask *task : changeable) {
        task->param.outputDir = path;
        updateTask(task);
    }
    emit tasksChanged();
}

void ConvertList::openOutputFolder()
{
    const ConversionTask *task = currentTask();
    if (!task)
        return;
    const QString path = QFileInfo::exists(task->outputPath) ? task->outputPath
                                                             : task->param.outputDir;
    QDesktopServices::openUrl(QUrl::fromLocalFile(path));
}

void ConvertList::slotDoubleClick(const QModelIndex &index)
{
    const ConversionTask *task = taskOf(m_list->topLevelItem(index.row()));
    if (task->status == ConversionTask::Finished)
        openOutputFolder();
    else
        editSelectedParameters();
}

/* === Appearance === */

void ConvertList::showBackgroundImage(bool show)
{
    const QString tip = show ? tr("Drag and drop files or folders here to add tasks.") : QString();
    m_list->viewport()->setStyleSheet(
        show ? QStringLiteral("background-image: url(:/other/icons/list_background.png);"
                              "background-position: center;"
                              "background-repeat: no-repeat;")
             : QString());
    m_list->viewport()->setStatusTip(tip);
    m_list->viewport()->setToolTip(tip);
}

void ConvertList::restoreColumns()
{
    static const int widths[NUM_COLUMNS] = {150, 190, 150, 60, 150, 170, 180};
    for (int i = 0; i < NUM_COLUMNS; ++i) {
        m_list->showColumn(i);
        m_list->header()->resizeSection(i, widths[i]);
    }
}

void ConvertList::slotHeaderContextMenu(const QPoint &point)
{
    QHeaderView *header = m_list->header();
    const bool lastVisible = (header->count() - header->hiddenSectionCount() == 1);
    const int current = header->logicalIndexAt(point);
    QMenu menu;

    if (current >= 0 && !lastVisible) {
        menu.addAction(tr("Hide \"%1\"").arg(m_list->headerItem()->text(current)), this,
                       [this, current]() { m_list->hideColumn(current); });
    }
    menu.addAction(tr("Restore All Columns"), this, &ConvertList::restoreColumns);
    menu.addSeparator();

    for (int i = 0; i < header->count(); ++i) {
        if (lastVisible && !m_list->isColumnHidden(i))
            continue; /* one column has to stay */
        QAction *action = menu.addAction(m_list->headerItem()->text(i));
        action->setCheckable(true);
        action->setChecked(!m_list->isColumnHidden(i));
        connect(action, &QAction::toggled, this,
                [this, i](bool visible) { m_list->setColumnHidden(i, !visible); });
    }
    menu.exec(header->mapToGlobal(point));
}
