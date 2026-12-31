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

#include "mainwindow.h"
#include "ui_mainwindow.h"
#include "aboutdialog.h"
#include "addtaskdialog.h"
#include "convertlist.h"
#include "detailspanel.h"
#include "extractdialog.h"
#include "optionsdialog.h"
#include "services/applog.h"
#include "services/constants.h"
#include "services/formatting.h"
#include "services/notification.h"
#include <QApplication>
#include <QCloseEvent>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QProgressBar>
#include <QRegularExpression>
#include <QSettings>
#include <QSplitter>
#include <QTimer>
#include <QUrl>

MainWindow::MainWindow(QWidget *parent, const QStringList& fileList) :
    QMainWindow(parent),
    ui(new Ui::MainWindow),
    m_list(new ConvertList(this)),
    m_details(new DetailsPanel(this)),
    m_splitter(new QSplitter(Qt::Vertical, this)),
    m_queueLabel(new QLabel(this)),
    m_queueProgress(new QProgressBar(this)),
    m_timer(new QTimer(this)),
    m_extractDialog(nullptr)
{
    ui->setupUi(this);

    setup_widgets();
    setup_menus();
    setup_toolbar(Constants::getSpaceSeparatedList("ToolbarEntries"));
    setup_statusbar();
    setup_appicon();

    load_settings();
    refresh();

    /* When the main window is completely loaded */
    if (!fileList.isEmpty())
        QTimer::singleShot(0, this, [this, fileList]() { add_files(fileList); });
}

MainWindow::~MainWindow()
{
    /* Its signals must not arrive when the parts of this window are gone */
    delete m_list;
    delete ui;
}

void MainWindow::conversion_started()
{
    m_timer->start(1000);
    refresh();
}

void MainWindow::conversion_stopped(bool by_user)
{
    m_timer->stop();
    refresh();
    if (by_user)
        return;

    const bool failed = m_list->countWithStatus(ConversionTask::Failed) > 0
                        || m_list->damagedCount() > 0 || m_list->loudCount() > 0;
    Notification::send(this, QStringLiteral(APP_NAME), tr("Conversion ended: %1.").arg(queue_summary()),
                       failed ? NotifyLevel::WARNING : NotifyLevel::INFO);
    QApplication::alert(this);
}

// Menu Events

void MainWindow::slotExtractSacd()
{
    if (!m_extractDialog) {
        m_extractDialog = new ExtractDialog(this);
        connect(m_extractDialog, &ExtractDialog::addToQueueRequested, this,
                [this](const QString &path) { add_files({path}); });
        connect(m_extractDialog, &ExtractDialog::addCopyToQueueRequested, this,
                [this](const QString &path, const DiscInfo &disc,
                       const std::shared_ptr<DiscCopy> &copy) {
                    auto *dialog = new AddTaskDialog(this);
                    dialog->addCopy(path, disc, copy);
                    add_tasks_of(dialog);
                });
        connect(m_extractDialog, &ExtractDialog::copyFinished, this, [this](bool succeeded) {
            Notification::send(this, QStringLiteral(APP_NAME),
                               succeeded ? tr("The disc was copied.")
                                         : tr("The disc could not be copied."),
                               succeeded ? NotifyLevel::INFO : NotifyLevel::WARNING);
            QApplication::alert(m_extractDialog);
        });
    }
    m_extractDialog->show();
    m_extractDialog->raise();
    m_extractDialog->activateWindow();
}

void MainWindow::slotStartConversion()
{
    if (m_list->countWithStatus(ConversionTask::Queued) == 0) {
        QMessageBox::information(this, windowTitle(),
                                 tr("Nothing to convert. Add files, or retry tasks of the list."));
    } else {
        m_list->start();
    }
}

void MainWindow::slotOpenSettingFolder()
{
    const QString file = QSettings().fileName();
    QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(file).absolutePath()));
}

void MainWindow::slotListContextMenu()
{
    QMenu menu;
    menu.addAction(ui->actionOpenOutputFolder);
    menu.addSeparator();
    menu.addAction(ui->actionSetParameters);
    menu.addAction(ui->actionChangeOutputDirectory);
    menu.addSeparator();
    menu.addAction(ui->actionRetry);
    menu.addAction(ui->actionRetryFailed);
    menu.addSeparator();
    menu.addAction(ui->actionRemoveSelectedItems);
    menu.exec(QCursor::pos());
}

// Events

void MainWindow::closeEvent(QCloseEvent *event)
{
    const bool copying = m_extractDialog && m_extractDialog->isCopying();
    QString question;
    if (m_list->isBusy() && copying)
        question = tr("A conversion and the copy of a disc are still in progress. Abort both?");
    else if (m_list->isBusy())
        question = tr("Conversion is still in progress. Abort?");
    else if (copying)
        question = tr("A disc is still being copied. Abort?");

    if (!question.isEmpty()
        && QMessageBox::warning(this, windowTitle(), question,
                                QMessageBox::Yes | QMessageBox::No,
                                QMessageBox::No) != QMessageBox::Yes) {
        event->ignore();
        return;
    }

    m_list->stop();
    if (m_extractDialog)
        m_extractDialog->hide(); /* deleted with this window, which cancels a copy */
    save_settings();
}

// Private Methods

void MainWindow::add_files(const QStringList &files)
{
    if (files.isEmpty())
        return;
    auto *dialog = new AddTaskDialog(this);
    dialog->addPaths(files);
    add_tasks_of(dialog);
}

void MainWindow::add_disc()
{
    const QString source = AddTaskDialog::chooseDisc(this);
    if (source.isEmpty())
        return;
    auto *dialog = new AddTaskDialog(this);
    dialog->addDisc(source);
    add_tasks_of(dialog);
}

/** Show the dialog, and delete it */
void MainWindow::add_tasks_of(AddTaskDialog *dialog)
{
    if (dialog->exec() == QDialog::Accepted)
        m_list->addTasks(dialog->parameters());
    dialog->deleteWhenRead();
}

void MainWindow::setup_widgets()
{
    m_splitter->addWidget(m_list);
    m_splitter->addWidget(m_details);
    m_splitter->setStretchFactor(0, 1);
    m_splitter->setChildrenCollapsible(false);
    m_splitter->setSizes({310, 270});
    ui->centralWidget->layout()->addWidget(m_splitter);

    connect(m_list, &ConvertList::started, this, &MainWindow::conversion_started);
    connect(m_list, &ConvertList::stopped, this, &MainWindow::conversion_stopped);
    connect(m_list, &ConvertList::tasksChanged, this, &MainWindow::refresh);
    connect(m_list, &ConvertList::itemSelectionChanged, this, &MainWindow::refresh);
    connect(m_list, &ConvertList::customContextMenuRequested,
            this, &MainWindow::slotListContextMenu);
    connect(m_list, &ConvertList::filesDropped, this, &MainWindow::add_files);
    connect(m_details, &DetailsPanel::retryRequested, m_list, &ConvertList::retrySelectedItems);
    connect(m_details, &DetailsPanel::openFolderRequested, m_list, &ConvertList::openOutputFolder);
    connect(m_timer, &QTimer::timeout, this, &MainWindow::refresh_statusbar);
}

void MainWindow::setup_menus()
{
    // File
    connect(ui->actionAddFiles, &QAction::triggered, this,
            [this]() { add_files(AddTaskDialog::chooseFiles(this)); });
    connect(ui->actionAddDisc, &QAction::triggered, this, &MainWindow::add_disc);
#ifdef SACD_NO_PS3DRIVE
    ui->actionAddDisc->setVisible(false);
#endif
    connect(ui->actionExtractSacd, &QAction::triggered, this, &MainWindow::slotExtractSacd);
    connect(ui->actionOptions, &QAction::triggered, this, [this]() { OptionsDialog(this).exec(); });
    connect(ui->actionExit, &QAction::triggered, this, &MainWindow::close);

    // Edit
    connect(ui->actionRemoveSelectedItems, &QAction::triggered,
            m_list, &ConvertList::removeSelectedItems);
    connect(ui->actionRemoveCompletedItems, &QAction::triggered,
            m_list, &ConvertList::removeCompletedItems);
    connect(ui->actionClearList, &QAction::triggered, m_list, &ConvertList::clear);
    connect(ui->actionSetParameters, &QAction::triggered,
            m_list, &ConvertList::editSelectedParameters);
    connect(ui->actionChangeOutputDirectory, &QAction::triggered,
            m_list, &ConvertList::changeSelectedOutputDirectory);
    connect(ui->actionOpenOutputFolder, &QAction::triggered,
            m_list, &ConvertList::openOutputFolder);
    connect(ui->actionOpenSettingFolder, &QAction::triggered,
            this, &MainWindow::slotOpenSettingFolder);

    // Convert
    connect(ui->actionStartConversion, &QAction::triggered, this, &MainWindow::slotStartConversion);
    connect(ui->actionStopConversion, &QAction::triggered, m_list, &ConvertList::stop);
    connect(ui->actionRetry, &QAction::triggered, m_list, &ConvertList::retrySelectedItems);
    connect(ui->actionRetryFailed, &QAction::triggered, m_list, &ConvertList::retryFailed);

    // View
    connect(ui->actionShowDetails, &QAction::toggled, m_details, &QWidget::setVisible);

    // Help
    connect(ui->actionOpenLogFile, &QAction::triggered, this,
            []() { QDesktopServices::openUrl(QUrl::fromLocalFile(AppLog::path())); });
    connect(ui->actionAboutQt, &QAction::triggered, this, [this]() { QMessageBox::aboutQt(this); });
    connect(ui->actionAbout, &QAction::triggered, this, [this]() { AboutDialog(this).exec(); });
}

void MainWindow::setup_toolbar(const QStringList &entries)
{
    // construct a table of available actions
    // map action name to action pointer
    QMap<QString, QAction*> toolbar_table;
#define ADD_ACTION(name) toolbar_table[QString(#name).toUpper()] = ui->action ## name
    ADD_ACTION(AddFiles);
    ADD_ACTION(AddDisc);
    ADD_ACTION(ExtractSacd);
    ADD_ACTION(Options);
    ADD_ACTION(Exit);
    ADD_ACTION(RemoveSelectedItems);
    ADD_ACTION(RemoveCompletedItems);
    ADD_ACTION(ClearList);
    ADD_ACTION(OpenOutputFolder);
    ADD_ACTION(OpenSettingFolder);
    ADD_ACTION(SetParameters);
    ADD_ACTION(ChangeOutputDirectory);
    ADD_ACTION(StartConversion);
    ADD_ACTION(StopConversion);
    ADD_ACTION(Retry);
    ADD_ACTION(RetryFailed);
    ADD_ACTION(ShowDetails);
    ADD_ACTION(OpenLogFile);
    ADD_ACTION(AboutQt);
    ADD_ACTION(About);
#undef ADD_ACTION

    for (const QString &name : entries) {
        const QString entry = name.toUpper(); // case-insensitive compare
        if (entry == "|") // separator
            ui->toolBar->addSeparator();
        else if (toolbar_table.contains(entry))
            ui->toolBar->addAction(toolbar_table[entry]);
    }
}

void MainWindow::setup_statusbar()
{
    m_queueProgress->setMaximumWidth(160);
    ui->statusBar->addPermanentWidget(m_queueLabel);
    ui->statusBar->addPermanentWidget(m_queueProgress);
}

// Fill window icon with multiple sizes of images.
void MainWindow::setup_appicon()
{
    QIcon icon;
    const QDir iconDir(":/app/icons/");
    const QRegularExpression pattern("^nexus_forge_[0-9]+x[0-9]+\\.png$");
    const QStringList files = iconDir.entryList();
    for (const QString &file : files) {
        if (pattern.match(file).hasMatch())
            icon.addPixmap(QPixmap(iconDir.absoluteFilePath(file)));
    }
    if (!icon.isNull())
        setWindowIcon(icon);
}

void MainWindow::load_settings()
{
    QSettings settings;
    restoreGeometry(settings.value("mainwindow/geometry").toByteArray());
    restoreState(settings.value("mainwindow/state").toByteArray());
    m_splitter->restoreState(settings.value("mainwindow/splitter").toByteArray());

    const bool show_details = settings.value("mainwindow/show_details", true).toBool();
    ui->actionShowDetails->setChecked(show_details);
    m_details->setVisible(show_details);
}

void MainWindow::save_settings()
{
    QSettings settings;
    settings.setValue("mainwindow/geometry", saveGeometry());
    settings.setValue("mainwindow/state", saveState());
    settings.setValue("mainwindow/splitter", m_splitter->saveState());
    settings.setValue("mainwindow/show_details", ui->actionShowDetails->isChecked());
}

void MainWindow::refresh()
{
    m_details->showTask(m_list->currentTask());
    refresh_action_states();
    refresh_statusbar();
    refresh_titlebar();
}

// Disable the actions that have nothing to work on
void MainWindow::refresh_action_states()
{
    const bool can_change = m_list->canChangeSelection();
    const int finished = m_list->countWithStatus(ConversionTask::Finished);
    const int failed = m_list->countWithStatus(ConversionTask::Failed);
    const int queued = m_list->countWithStatus(ConversionTask::Queued);

    ui->actionSetParameters->setEnabled(can_change);
    ui->actionChangeOutputDirectory->setEnabled(can_change);
    ui->actionRemoveSelectedItems->setEnabled(can_change);
    ui->actionRetry->setEnabled(can_change);
    ui->actionRetryFailed->setEnabled(failed > 0);
    ui->actionRemoveCompletedItems->setEnabled(finished > 0);
    ui->actionClearList->setEnabled(queued + finished + failed > 0);
    ui->actionOpenOutputFolder->setEnabled(m_list->currentTask() != nullptr);
    ui->actionStartConversion->setEnabled(!m_list->isBusy());
    ui->actionStopConversion->setEnabled(m_list->countWithStatus(ConversionTask::Running) > 0);
}

/** Such as "9 finished, 1 failed" */
QString MainWindow::queue_summary() const
{
    QStringList parts;
    if (const int n = m_list->countWithStatus(ConversionTask::Queued))
        parts << tr("%1 queued").arg(n);
    if (const int n = m_list->countWithStatus(ConversionTask::Finished))
        parts << tr("%1 finished").arg(n);
    if (const int n = m_list->countWithStatus(ConversionTask::Failed))
        parts << tr("%1 failed").arg(n);
    if (const int n = m_list->damagedCount())
        parts << tr("%1 with silent spots").arg(n);
    if (const int n = m_list->loudCount())
        parts << tr("%1 too loud").arg(n);
    return parts.join(QStringLiteral(", "));
}

void MainWindow::refresh_statusbar()
{
    const bool busy = m_list->isBusy();
    m_queueProgress->setVisible(busy);
    if (!busy) {
        m_queueLabel->setText(queue_summary());
        return;
    }

    const ConvertList::QueueProgress progress = m_list->queueProgress();
    QStringList parts{tr("Elapsed: %1").arg(Formatting::duration(progress.elapsedMs / 1000.0))};
    if (progress.secondsLeft >= 0.0)
        parts << tr("Left: %1").arg(Formatting::duration(progress.secondsLeft));
    m_queueLabel->setText(parts.join(QStringLiteral("   \u00b7   ")));
    m_queueProgress->setValue(static_cast<int>(progress.percent));
}

void MainWindow::refresh_titlebar()
{
    const int count = m_list->count();
    const int ended = m_list->countWithStatus(ConversionTask::Finished)
                      + m_list->countWithStatus(ConversionTask::Failed);
    if (m_list->isBusy()) {
        //: Converting the %1-th file in %2 files. %2 is the number of files.
        setWindowTitle(tr("Nexus Forge - Converting %1/%2").arg(qMin(ended + 1, count)).arg(count));
    } else {
        setWindowTitle(tr("Nexus Forge"));
    }
}
