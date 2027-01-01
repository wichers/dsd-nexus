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

#include "mainwindow.h"
#include "aboutdialog.h"
#include "discspage.h"
#include "emptypage.h"
#include "entrylooks.h"
#include "fold.h"
#include "icons.h"
#ifndef SACD_NO_PS3DRIVE
#include "opendiscdialog.h"
#endif
#include "pipeline/session.h"
#include "playerbar.h"
#include "queuepage.h"
#include "services/applog.h"
#include "sidebar.h"

#include <QApplication>
#include <QCloseEvent>
#include <QDesktopServices>
#include <QFileDialog>
#include <QFileInfo>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QSettings>
#include <QSplitter>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QUrl>
#include <QVBoxLayout>

namespace {

const QString GEOMETRY_KEY = QStringLiteral("mainwindow/geometry");
const QString SIDEBAR_KEY = QStringLiteral("mainwindow/sidebar");
const QString QUEUE_KEY = QStringLiteral("mainwindow/queue");
const QString STEPS_KEY = QStringLiteral("mainwindow/show_steps");
const QString FOLDER_KEY = QStringLiteral("addtask/last_source_dir");

QFrame *createLine(QWidget *parent)
{
    auto *line = new QFrame(parent);
    line->setFrameShape(QFrame::HLine);
    line->setFrameShadow(QFrame::Plain);
    line->setForegroundRole(QPalette::Mid);
    line->setFixedHeight(1);
    return line;
}

QString lastFolder()
{
    return QSettings().value(FOLDER_KEY, QStandardPaths::writableLocation(QStandardPaths::HomeLocation))
        .toString();
}

} // namespace

MainWindow::MainWindow(Session &session, QWidget *parent)
    : QMainWindow(parent)
    , m_session(session)
{
    setAcceptDrops(true);
    createActions();

    auto *openMenu = new QMenu(this);
    openMenu->addActions({m_openFiles, m_openFolder, m_openDisc});
    auto *content = new QWidget(this);
    m_splitter = new QSplitter(Qt::Horizontal, content);
    m_sidebar = new Sidebar(m_session.library, openMenu, [this](int row) {
        return EntryLooks::ofAlbum(m_session.library.at(row), m_session);
    }, m_splitter);
    m_pages = new QStackedWidget(m_splitter);
    m_emptyPage = new EmptyPage(m_openFiles, m_openDisc, m_pages);
    m_discsPage = new DiscsPage(m_session, m_pages);
    m_queuePage = new QueuePage(m_session.queue, m_pages);
    m_pages->addWidget(m_emptyPage);
    m_pages->addWidget(m_discsPage);
    m_pages->addWidget(m_queuePage);
    m_pages->setAutoFillBackground(true);
    m_pages->setBackgroundRole(QPalette::Base);
    m_splitter->addWidget(m_sidebar);
    m_splitter->addWidget(m_pages);
    m_splitter->setStretchFactor(1, 1);
    m_splitter->setChildrenCollapsible(false);
    m_splitter->setHandleWidth(1);
    m_splitter->setSizes({236, 764});
    m_sidebar->setMinimumWidth(180);
    m_playerBar = new PlayerBar(m_session.player, m_session.discPlayer, m_session.devices, content);

    auto *layout = new QVBoxLayout(content);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(createLine(content));
    layout->addWidget(m_splitter, 1);
    layout->addWidget(createLine(content));
    layout->addWidget(m_playerBar);
    setCentralWidget(content);
    setMinimumSize(900, 560);

    createMenus();
    connect(m_sidebar, &Sidebar::selectionChanged, this, &MainWindow::showPage);
    connect(m_sidebar, &Sidebar::copyActivated, this, &MainWindow::showCopy);
    connect(m_discsPage, &DiscsPage::changed, this, [this] { m_playerBar->offerStart(m_discsPage->canPlay()); });
    connect(m_playerBar, &PlayerBar::startRequested, m_discsPage, &DiscsPage::startPlaying);
    connectSession();
    restoreLayout();
    showPage();
    showQueue();
}

MainWindow::~MainWindow()
{
    m_session.disconnect(this);
    for (QObject *part : std::initializer_list<QObject *>{&m_session.library, &m_session.player,
                                                          &m_session.discPlayer, &m_session.copier,
                                                          &m_session.queue})
        part->disconnect(this);
    delete takeCentralWidget();
}

/* === Parts === */

void MainWindow::createActions()
{
    const auto create = [this](const QString &icon, const QString &text, const char *name) {
        auto *action = new QAction(Icons::icon(icon), text, this);
        action->setObjectName(QLatin1String(name));
        return action;
    };
    m_openFiles = create(QStringLiteral("file-music"), tr("Open Files..."), "openFilesAction");
    m_openFiles->setShortcut(QKeySequence::Open);
    m_openFolder = create(QStringLiteral("folder-open"), tr("Open Folder..."), "openFolderAction");
    m_openDisc = create(QStringLiteral("hard-drive"), tr("Open Disc..."), "openDiscAction");
    m_selectAll = new QAction(tr("Select All Discs"), this);
    m_selectAll->setShortcut(QKeySequence::SelectAll);
    m_showQueue = create(QStringLiteral("list-music"), tr("Queue"), "showQueue");

    connect(m_openFiles, &QAction::triggered, this, &MainWindow::openFiles);
    connect(m_openFolder, &QAction::triggered, this, &MainWindow::openFolder);
#ifdef SACD_NO_PS3DRIVE
    m_openDisc->setVisible(false);
#else
    connect(m_openDisc, &QAction::triggered, this, &MainWindow::openDisc);
#endif
    connect(m_selectAll, &QAction::triggered, this, [this] { m_sidebar->selectAllAlbums(); });
    connect(m_showQueue, &QAction::triggered, this, [this] { m_sidebar->selectQueue(); });
}

void MainWindow::createMenus()
{
    QMenu *file = menuBar()->addMenu(tr("&File"));
    file->addActions({m_openFiles, m_openFolder, m_openDisc});
    file->addSeparator();
    m_discsPage->fillFileMenu(file);
    file->addSeparator();
    QAction *quit = file->addAction(tr("Quit"), this, &QWidget::close);
    quit->setShortcut(Qt::CTRL | Qt::Key_Q);
    quit->setMenuRole(QAction::QuitRole);

    QMenu *edit = menuBar()->addMenu(tr("&Edit"));
    edit->addAction(m_selectAll);
    m_discsPage->fillEditMenu(edit);
    edit->addSeparator();
    m_queuePage->fillEditMenu(edit);

    m_playerBar->fillMenu(menuBar()->addMenu(tr("&Play")));

    QMenu *convert = menuBar()->addMenu(tr("&Convert"));
    m_discsPage->fillConvertMenu(convert);
    convert->addSeparator();
    m_queuePage->fillConvertMenu(convert);

    QMenu *view = menuBar()->addMenu(tr("&View"));
    view->addAction(m_showQueue);
    QAction *steps = view->addAction(tr("Steps of the Conversion"));
    steps->setCheckable(true);
    steps->setChecked(m_queuePage->steps()->isOpen());
    connect(steps, &QAction::toggled, m_queuePage->steps(), &Fold::setOpen);
    connect(m_queuePage->steps(), &Fold::toggled, steps, &QAction::setChecked);

    QMenu *help = menuBar()->addMenu(tr("&Help"));
    help->addAction(tr("Open Log File"), this, [] {
        QDesktopServices::openUrl(QUrl::fromLocalFile(AppLog::path()));
    });
    help->addAction(tr("Open Settings Folder"), this, [] {
        QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(QSettings().fileName()).absolutePath()));
    });
    help->addSeparator();
    QAction *about = help->addAction(tr("About Nexus Forge"), this, [this] { AboutDialog(this).exec(); });
    about->setMenuRole(QAction::AboutRole);
}

void MainWindow::connectSession()
{
    const auto updateSidebar = [this] { m_sidebar->updateAlbums(); };
    connect(&m_session.library, &DiscLibrary::opened, this, [this](const QList<int> &ids) {
        if (ids.isEmpty())
            showError(tr("There are no SACD images, DSF or DSDIFF files in what you opened."));
        else
            m_sidebar->selectAlbums(ids);
    });

    connect(&m_session.player, &Player::stateChanged, this, updateSidebar);
    connect(&m_session.discPlayer, &DiscPlayer::trackChanged, this, updateSidebar);
    connect(&m_session.discPlayer, &DiscPlayer::failed, this, &MainWindow::showError);

    const ConversionQueue &queue = m_session.queue;
    connect(&queue, &QAbstractItemModel::dataChanged, this, &MainWindow::showQueue);
    connect(&queue, &QAbstractItemModel::rowsInserted, this, &MainWindow::showQueue);
    connect(&queue, &QAbstractItemModel::rowsRemoved, this, &MainWindow::showQueue);
    connect(&queue, &ConversionQueue::stopped, this, &MainWindow::endConversion);

    const DiscCopier &copier = m_session.copier;
    const auto updateCopy = [this] {
        const EntryLook look = EntryLooks::ofCopy(m_session.copier);
        m_sidebar->setCopy(m_session.copier.isCopying() ? &look : nullptr);
        m_sidebar->updateAlbums();
    };
    connect(&copier, &DiscCopier::progressChanged, this, updateCopy);
    connect(&copier, &DiscCopier::started, this, updateCopy);
    connect(&copier, &DiscCopier::finished, this,
            [this, updateCopy](ExtractWorker::Result result, const QString &error) {
        updateCopy();
        endCopy(result == ExtractWorker::Failed, result == ExtractWorker::Cancelled, error);
    });
}

/* === Opening === */

void MainWindow::openPaths(const QStringList &paths)
{
    m_session.library.openPaths(paths);
}

void MainWindow::openFiles()
{
    const QString patterns = DiscLibrary::namePatterns().join(QLatin1Char(' '));
    const QStringList files = QFileDialog::getOpenFileNames(
        this, tr("Open Files"), lastFolder(),
        tr("SACD images and DSD files (%1);;All files (*)").arg(patterns));
    if (files.isEmpty())
        return;
    QSettings().setValue(FOLDER_KEY, QFileInfo(files.first()).absolutePath());
    openPaths(files);
}

void MainWindow::openFolder()
{
    const QString folder = QFileDialog::getExistingDirectory(this, tr("Open Folder"), lastFolder());
    if (folder.isEmpty())
        return;
    QSettings().setValue(FOLDER_KEY, folder);
    openPaths({folder});
}

#ifndef SACD_NO_PS3DRIVE
void MainWindow::openDisc()
{
    OpenDiscDialog dialog(this);
    connect(&dialog, &OpenDiscDialog::sourceNeeded, &m_session.discPlayer, &DiscPlayer::stopUsing);
    if (dialog.exec() == QDialog::Accepted)
        m_session.library.openDisc(dialog.source());
}
#endif

void MainWindow::dragEnterEvent(QDragEnterEvent *event)
{
    if (event->mimeData()->hasUrls())
        event->acceptProposedAction();
}

void MainWindow::dropEvent(QDropEvent *event)
{
    QStringList paths;
    const QList<QUrl> urls = event->mimeData()->urls();
    for (const QUrl &url : urls) {
        if (url.isLocalFile())
            paths << url.toLocalFile();
    }
    openPaths(paths);
    event->acceptProposedAction();
}

/* === What is shown === */

void MainWindow::showPage()
{
    const bool isQueue = m_sidebar->isQueueSelected();
    const QList<int> ids = m_sidebar->selectedAlbums();
    m_selectAll->setEnabled(!isQueue);
    m_discsPage->setAlbums(ids);
    m_pages->setCurrentWidget(isQueue ? static_cast<QWidget *>(m_queuePage)
                              : ids.isEmpty() ? static_cast<QWidget *>(m_emptyPage) : m_discsPage);
}

void MainWindow::showQueue()
{
    const ConversionQueue &queue = m_session.queue;
    m_sidebar->setQueue(EntryLooks::ofQueue(queue));
    m_sidebar->updateAlbums();
    if (queue.isBusy()) {
        const ConversionQueue::Progress progress = queue.progress();
        setWindowTitle(tr("Nexus Forge - Converting %1/%2").arg(progress.position).arg(progress.total));
    } else {
        setWindowTitle(tr("Nexus Forge"));
    }
}

/** Show the album that is being copied */
void MainWindow::showCopy()
{
    const DiscLibrary &library = m_session.library;
    for (int row = 0; row < library.count(); ++row) {
        if (m_session.isCopied(library.at(row)))
            m_sidebar->selectAlbums({library.at(row).id});
    }
}

void MainWindow::showError(const QString &message)
{
    auto *box = new QMessageBox(QMessageBox::Warning, tr("Nexus Forge"), message, QMessageBox::Ok, this);
    box->setTextFormat(Qt::PlainText);
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->open();
}

/* === Ends === */

void MainWindow::endConversion(bool byUser)
{
    showQueue();
    if (byUser)
        return;
    bool hasProblem = false;
    for (int row = 0; row < m_session.queue.count(); ++row) {
        const ConversionTask &task = m_session.queue.at(row);
        hasProblem = hasProblem || task.status == ConversionTask::Failed || task.hasProblems();
    }
    emit notified(tr("Conversion ended: %1.").arg(m_session.queue.summary()), hasProblem);
    QApplication::alert(this);
}

void MainWindow::endCopy(bool hasFailed, bool isCancelled, const QString &error)
{
    if (isCancelled)
        return;
    const QString message = hasFailed ? tr("The disc could not be copied.") : tr("The disc was copied.");
    emit notified(message, hasFailed);
    QApplication::alert(this);
    if (hasFailed)
        showError(tr("%1 %2").arg(message, error));
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    const bool isConverting = m_session.queue.isBusy();
    const bool isCopying = m_session.copier.isCopying();
    QString question;
    if (isConverting && isCopying)
        question = tr("A conversion and the copy of a disc are still in progress. Abort both?");
    else if (isConverting)
        question = tr("A conversion is still in progress. Abort it?");
    else if (isCopying)
        question = tr("A disc is still being copied. Abort that?");
    if (!question.isEmpty()
        && QMessageBox::warning(this, tr("Nexus Forge"), question, QMessageBox::Yes | QMessageBox::No,
                                QMessageBox::No) != QMessageBox::Yes) {
        event->ignore();
        return;
    }
    m_session.player.stop();
    m_session.queue.stop();
    m_session.copier.cancel();
    saveLayout();
}

void MainWindow::restoreLayout()
{
    const QSettings settings;
    if (!restoreGeometry(settings.value(GEOMETRY_KEY).toByteArray()))
        resize(1120, 720);
    m_splitter->restoreState(settings.value(SIDEBAR_KEY).toByteArray());
    m_queuePage->splitter()->restoreState(settings.value(QUEUE_KEY).toByteArray());
    m_queuePage->steps()->setOpen(settings.value(STEPS_KEY, true).toBool());
}

void MainWindow::saveLayout()
{
    QSettings settings;
    settings.setValue(GEOMETRY_KEY, saveGeometry());
    settings.setValue(SIDEBAR_KEY, m_splitter->saveState());
    settings.setValue(QUEUE_KEY, m_queuePage->splitter()->saveState());
    settings.setValue(STEPS_KEY, m_queuePage->steps()->isOpen());
}
