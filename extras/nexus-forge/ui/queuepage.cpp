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

#include "queuepage.h"
#include "bigtext.h"
#include "fold.h"
#include "icons.h"
#include "outputdialog.h"
#include "pipeline/conversionqueue.h"
#include "services/formatting.h"
#include "slimbar.h"
#include "tableparts.h"
#include "taskdetails.h"
#include "textline.h"

#include <QAction>
#include <QDesktopServices>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QSplitter>
#include <QToolButton>
#include <QTreeView>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>

namespace {

constexpr int PROGRESS_WIDTH = 200;
constexpr int BAR_HEIGHT = 5;
constexpr int BAR_GAP = 3;
constexpr int ROW_PADDING = 5;

Tone toneOf(const ConversionTask &task)
{
    switch (task.status) {
    case ConversionTask::Queued:    return Tone::Muted;
    case ConversionTask::Failed:    return Tone::Bad;
    case ConversionTask::Finished:  return task.hasProblems() ? Tone::Warning : Tone::Good;
    case ConversionTask::Running:
    case ConversionTask::Stopping:  break;
    }
    return Tone::Normal;
}

/** Shows the state in its colour, with a bar below it while a task runs */
class TaskDelegate : public TableDelegate
{
public:
    TaskDelegate(const ConversionQueue &queue, QObject *parent)
        : TableDelegate(ROW_PADDING + (BAR_GAP + BAR_HEIGHT) / 2, parent), m_queue(queue) {}

protected:
    void paintContent(QPainter *painter, const QStyleOptionViewItem &cell, const QModelIndex &index,
                      const QRect &area) const override
    {
        if (index.column() != ConversionQueue::ProgressColumn) {
            TableDelegate::paintContent(painter, cell, index, area);
            return;
        }
        const ConversionTask &task = m_queue.at(index.row());
        const bool isSelected = cell.state & QStyle::State_Selected;
        const int height = cell.fontMetrics.height();
        const bool hasBar = task.status == ConversionTask::Running;
        QRect line(area.left(), 0, area.width(), height);
        line.moveTop(area.center().y() - (height + (hasBar ? BAR_GAP + BAR_HEIGHT : 0)) / 2);
        if (!isSelected)
            painter->setPen(toneColor(toneOf(task), cell.palette));
        painter->drawText(line, Qt::AlignLeft | Qt::AlignVCenter,
                          cell.fontMetrics.elidedText(cell.text, Qt::ElideRight, line.width()));
        if (hasBar) {
            SlimBar::paint(painter, QRect(area.left(), line.bottom() + 1 + BAR_GAP, area.width(), BAR_HEIGHT),
                           task.stats.progress().totalPercent,
                           isSelected ? textColor(cell) : toneColor(Tone::Accent, cell.palette), textColor(cell));
        }
    }

private:
    const ConversionQueue &m_queue;
};

} // namespace

QueuePage::QueuePage(ConversionQueue &queue, QWidget *parent)
    : QWidget(parent)
    , m_queue(queue)
    , m_splitter(new QSplitter(Qt::Vertical, this))
    , m_tasks(new QTreeView(this))
    , m_empty(new QLabel(tr("Nothing is queued. Open an album and choose Convert."), this))
    , m_details(new TaskDetails(this))
{
    createActions();
    createTable();
    m_empty->setAlignment(Qt::AlignCenter);
    m_empty->setForegroundRole(QPalette::PlaceholderText);

    m_splitter->addWidget(m_tasks);
    m_splitter->addWidget(m_details);
    m_splitter->setChildrenCollapsible(false);
    m_splitter->setStretchFactor(0, 1);
    m_splitter->setSizes({300, 240});

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addLayout(createHead());
    layout->addWidget(m_splitter, 1);
    layout->addWidget(m_empty, 1);

    connect(m_details, &TaskDetails::retryRequested, m_retry, &QAction::trigger);
    connect(m_details, &TaskDetails::openFolderRequested, this, &QueuePage::openOutputFolder);
    connect(m_details, &TaskDetails::settingsRequested, m_settings, &QAction::trigger);
    connect(m_details, &TaskDetails::trackTicked, this, [this](int number, bool isChosen) {
        m_queue.setTrackChosen(currentRow(), number, isChosen);
    });

    connect(&m_queue, &QAbstractItemModel::dataChanged, this, &QueuePage::refresh);
    connect(&m_queue, &QAbstractItemModel::rowsInserted, this, &QueuePage::refresh);
    connect(&m_queue, &QAbstractItemModel::rowsRemoved, this, &QueuePage::refresh);
    connect(&m_queue, &QAbstractItemModel::rowsMoved, this, &QueuePage::refresh);
    connect(&m_queue, &ConversionQueue::stopped, this, &QueuePage::refresh);
    connect(m_tasks->selectionModel(), &QItemSelectionModel::selectionChanged, this, &QueuePage::refresh);
    refresh();
}

Fold *QueuePage::steps() const
{
    return m_details->steps();
}

/* === Parts === */

void QueuePage::createActions()
{
    const auto create = [this](const QString &text, const char *name, const QString &icon = QString()) {
        auto *action = new QAction(text, this);
        action->setObjectName(QLatin1String(name));
        if (!icon.isEmpty())
            action->setIcon(Icons::icon(icon));
        return action;
    };
    m_start = create(tr("Start Queue"), "startQueue", QStringLiteral("play"));
    m_start->setShortcut(Qt::Key_F5);
    m_stop = create(tr("Stop Queue"), "stopQueue", QStringLiteral("square"));
    m_retryFailed = create(tr("Retry Failed"), "retryFailed", QStringLiteral("rotate-ccw"));
    m_removeFinished = create(tr("Remove Completed Tasks"), "removeFinished", QStringLiteral("eraser"));
    m_clear = create(tr("Clear Queue"), "clearQueue");
    m_settings = create(tr("Output Settings of Task..."), "taskSettings", QStringLiteral("sliders-horizontal"));
    m_folder = create(tr("Change Output Folder of Task..."), "taskFolder");
    m_openFolder = create(tr("Open Output Folder"), "openOutputFolder", QStringLiteral("folder-open"));
    m_retry = create(tr("Retry"), "retryTask", QStringLiteral("rotate-ccw"));
    m_remove = create(tr("Remove Task"), "removeTask");
    m_remove->setShortcut(Qt::Key_Delete);

    /* The buttons on this page need fewer words */
    m_start->setIconText(tr("Start"));
    m_stop->setIconText(tr("Stop"));
    m_removeFinished->setIconText(tr("Remove Completed"));

    connect(m_start, &QAction::triggered, &m_queue, &ConversionQueue::start);
    connect(m_stop, &QAction::triggered, &m_queue, &ConversionQueue::stop);
    connect(m_retryFailed, &QAction::triggered, &m_queue, &ConversionQueue::retryFailed);
    connect(m_removeFinished, &QAction::triggered, &m_queue, &ConversionQueue::removeFinished);
    connect(m_clear, &QAction::triggered, &m_queue, &ConversionQueue::clear);
    connect(m_settings, &QAction::triggered, this, &QueuePage::editSettings);
    connect(m_folder, &QAction::triggered, this, &QueuePage::changeOutputFolder);
    connect(m_openFolder, &QAction::triggered, this, &QueuePage::openOutputFolder);
    connect(m_retry, &QAction::triggered, this, [this] { m_queue.retry(commandRows()); });
    connect(m_remove, &QAction::triggered, this, [this] { m_queue.remove(selectedRows()); });
}

void QueuePage::fillEditMenu(QMenu *menu)
{
    menu->addActions({m_settings, m_folder, m_openFolder});
    menu->addSeparator();
    menu->addActions({m_remove, m_removeFinished, m_clear});
}

void QueuePage::fillConvertMenu(QMenu *menu)
{
    menu->addActions({m_start, m_stop, m_retryFailed});
}

QLayout *QueuePage::createHead()
{
    auto *title = new QLabel(tr("Queue"), this);
    title->setFont(bigText(title->font(), 1.5));
    m_summary = new TextLine(this, Tone::Muted);
    m_summary->setObjectName(QStringLiteral("summary"));
    auto *texts = new QVBoxLayout();
    texts->setSpacing(1);
    texts->addWidget(title);
    texts->addWidget(m_summary);

    auto *layout = new QHBoxLayout();
    layout->setContentsMargins(20, 16, 20, 12);
    layout->setSpacing(8);
    layout->addLayout(texts, 1);
    for (QAction *action : {m_retryFailed, m_removeFinished, m_start, m_stop}) {
        auto *button = new QToolButton(this);
        button->setDefaultAction(action);
        button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        button->setAutoRaise(action == m_retryFailed || action == m_removeFinished);
        button->setFocusPolicy(Qt::TabFocus);
        layout->addWidget(button);
        if (action == m_start)
            m_startButton = button;
        else if (action == m_stop)
            m_stopButton = button;
    }
    return layout;
}

void QueuePage::createTable()
{
    m_tasks->setObjectName(QStringLiteral("tasks"));
    m_tasks->setAccessibleName(tr("Tasks"));
    m_tasks->setHeader(new TableHeader(m_tasks));
    m_tasks->setModel(&m_queue);
    m_tasks->setItemDelegate(new TaskDelegate(m_queue, m_tasks));
    m_tasks->setRootIsDecorated(false);
    m_tasks->setUniformRowHeights(true);
    m_tasks->setAllColumnsShowFocus(true);
    m_tasks->setFrameShape(QFrame::NoFrame);
    m_tasks->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_tasks->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_tasks->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_tasks->setDragDropMode(QAbstractItemView::InternalMove);
    m_tasks->setDragDropOverwriteMode(false);
    m_tasks->setContextMenuPolicy(Qt::CustomContextMenu);

    QHeaderView *header = m_tasks->header();
    header->setSectionResizeMode(ConversionQueue::AlbumColumn, QHeaderView::Stretch);
    header->setSectionResizeMode(ConversionQueue::ArtistColumn, QHeaderView::Stretch);
    header->setSectionResizeMode(ConversionQueue::TracksColumn, QHeaderView::ResizeToContents);
    header->setSectionResizeMode(ConversionQueue::FormatsColumn, QHeaderView::ResizeToContents);
    header->setSectionResizeMode(ConversionQueue::ProgressColumn, QHeaderView::Fixed);
    header->resizeSection(ConversionQueue::ProgressColumn, PROGRESS_WIDTH);

    connect(m_tasks, &QWidget::customContextMenuRequested, this, &QueuePage::showTaskMenu);
    connect(m_tasks, &QTreeView::doubleClicked, this, [this](const QModelIndex &index) {
        if (m_queue.at(index.row()).status == ConversionTask::Finished)
            openOutputFolder();
        else
            m_settings->trigger();
    });
}

/* === Selection === */

QList<int> QueuePage::selectedRows() const
{
    QList<int> rows;
    const QModelIndexList selected = m_tasks->selectionModel()->selectedRows();
    for (const QModelIndex &index : selected)
        rows << index.row();
    std::sort(rows.begin(), rows.end());
    return rows;
}

QList<int> QueuePage::commandRows() const
{
    const QList<int> selected = selectedRows();
    return selected.isEmpty() && currentRow() >= 0 ? QList<int>{currentRow()} : selected;
}

QList<int> QueuePage::changeableRows() const
{
    QList<int> rows = commandRows();
    rows.removeIf([this](int row) { return m_queue.at(row).isActive(); });
    return rows;
}

int QueuePage::currentRow() const
{
    const QModelIndexList selected = m_tasks->selectionModel()->selectedRows();
    if (!selected.isEmpty()) {
        const QModelIndex current = m_tasks->currentIndex().siblingAtColumn(0);
        return (selected.contains(current) ? current : selected.first()).row();
    }
    for (int row = 0; row < m_queue.count(); ++row) {
        if (m_queue.at(row).isActive())
            return row;
    }
    return m_queue.count() > 0 ? 0 : -1;
}

void QueuePage::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    refresh();
}

void QueuePage::hideEvent(QHideEvent *event)
{
    QWidget::hideEvent(event);
    refresh();
}

void QueuePage::refresh()
{
    const int count = m_queue.count();
    const int current = currentRow();
    m_empty->setVisible(count == 0);
    m_splitter->setVisible(count > 0);
    if (current >= 0)
        m_details->showTask(m_queue.at(current));
    m_summary->setText(m_queue.progressText());

    m_start->setEnabled(!m_queue.isBusy() && m_queue.countOf(ConversionTask::Queued) > 0);
    m_stop->setEnabled(m_queue.countOf(ConversionTask::Running) > 0);
    m_startButton->setVisible(!m_queue.isBusy());
    m_stopButton->setVisible(m_queue.isBusy());
    m_retryFailed->setEnabled(m_queue.countOf(ConversionTask::Failed) > 0);
    m_removeFinished->setEnabled(m_queue.countOf(ConversionTask::Finished) > 0);
    m_clear->setEnabled(count > (m_queue.isBusy() ? 1 : 0));

    /* Only while the tasks can be seen, because other pages have commands with the same keys */
    const bool isShown = isVisible();
    const QList<int> rows = commandRows();
    const bool canChange = isShown && !changeableRows().isEmpty();
    m_settings->setEnabled(canChange);
    m_folder->setEnabled(canChange);
    /* After a task was removed, the same key must not remove one that the user did not select */
    m_remove->setEnabled(canChange && !selectedRows().isEmpty());
    m_retry->setEnabled(isShown && std::any_of(rows.cbegin(), rows.cend(), [this](int row) {
        return m_queue.at(row).hasEnded();
    }));
    m_openFolder->setEnabled(isShown && current >= 0);
}

/* === Commands === */

void QueuePage::showTaskMenu(const QPoint &position)
{
    if (!m_tasks->indexAt(position).isValid())
        return;
    QMenu menu(this);
    menu.addActions({m_settings, m_folder, m_openFolder});
    menu.addSeparator();
    menu.addActions({m_retry, m_remove});
    menu.exec(m_tasks->viewport()->mapToGlobal(position));
}

void QueuePage::editSettings()
{
    const QList<int> rows = changeableRows();
    if (rows.isEmpty())
        return;
    const QString name = rows.size() == 1 ? m_queue.at(rows.first()).title()
                                          : tr("%1 Tasks").arg(rows.size());
    OutputDialog dialog(name, m_queue.at(rows.first()).param, this);
    if (dialog.exec() == QDialog::Accepted && !m_queue.setSettings(rows, dialog.parameters()))
        explainUnchanged();
}

void QueuePage::changeOutputFolder()
{
    const QList<int> rows = changeableRows();
    if (rows.isEmpty())
        return;
    const QString folder = QFileDialog::getExistingDirectory(this, tr("Select Output Folder"),
                                                             m_queue.at(rows.first()).param.outputDir);
    if (!folder.isEmpty() && !m_queue.setOutputFolder(rows, folder))
        explainUnchanged();
}

/** The queue goes on while a dialog is open */
void QueuePage::explainUnchanged()
{
    const ConversionTask *running = m_queue.running();
    QMessageBox::information(this, tr("Task Not Changed"),
                             tr("The conversion of \"%1\" has started in the meantime, with the settings "
                                "that it had.").arg(running ? running->title() : QString()));
}

/** The folder of the album, or the one for all albums if there is nothing yet */
void QueuePage::openOutputFolder()
{
    const ConversionTask &task = m_queue.at(currentRow());
    const QString folder = QFileInfo::exists(task.outputPath) ? task.outputPath : task.param.outputDir;
    QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
}
