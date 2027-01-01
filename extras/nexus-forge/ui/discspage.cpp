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

#include "discspage.h"
#include "albumpage.h"
#include "convertstrip.h"
#include "copydialog.h"
#include "icons.h"
#include "outputdialog.h"
#include "pipeline/discsource.h"
#include "pipeline/outputsettings.h"
#include "pipeline/session.h"
#include "selectionpage.h"
#include "services/formatting.h"
#include "tracktable.h"

#include <QAction>
#include <QDir>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QStackedWidget>
#include <QVBoxLayout>

namespace {

constexpr int REFRESH_INTERVAL_MS = 100;

} // namespace

DiscsPage::DiscsPage(Session &session, QWidget *parent)
    : QWidget(parent)
    , m_session(session)
    , m_settings(OutputSettings::load())
    , m_pages(new QStackedWidget(this))
    , m_album(new AlbumPage(this))
    , m_selection(new SelectionPage(this))
    , m_copyStrip(new CopyStrip(this))
    , m_convertStrip(new ConvertStrip(this))
{
    m_pages->addWidget(m_album);
    m_pages->addWidget(m_selection);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(m_pages, 1);
    layout->addWidget(m_copyStrip);
    layout->addWidget(m_convertStrip);
    m_later.setSingleShot(true);
    m_later.setInterval(REFRESH_INTERVAL_MS);
    connect(&m_later, &QTimer::timeout, this, &DiscsPage::refresh);
    createActions();
    connectAll();
    refresh();
}

void DiscsPage::createActions()
{
    const auto create = [this](const QString &text, const char *name, const QString &icon = QString()) {
        auto *action = new QAction(text, this);
        action->setObjectName(QLatin1String(name));
        if (!icon.isEmpty())
            action->setIcon(Icons::icon(icon));
        return action;
    };
    m_copy = create(tr("Copy to ISO File..."), "copyAlbum", QStringLiteral("download"));
    m_close = create(tr("Close"), "closeAlbum");
    m_close->setShortcut(Qt::Key_Delete);
    m_editSettings = create(tr("Output Settings..."), "outputSettings", QStringLiteral("sliders-horizontal"));
    m_tickAll = create(tr("Tick All Tracks"), "tickAll");
    m_untickAll = create(tr("Untick All Tracks"), "untickAll");
    m_convert = create(tr("Convert"), "convertAlbums");
    m_add = create(tr("Add to Queue"), "queueAlbums", QStringLiteral("list-music"));

    connect(m_copy, &QAction::triggered, this, &DiscsPage::copyDisc);
    connect(m_close, &QAction::triggered, this, &DiscsPage::close);
    connect(m_editSettings, &QAction::triggered, this, &DiscsPage::editSettings);
    connect(m_tickAll, &QAction::triggered, this, [this] { tickAll(true); });
    connect(m_untickAll, &QAction::triggered, this, [this] { tickAll(false); });
    connect(m_convert, &QAction::triggered, this, [this] { addTasks(true); });
    connect(m_add, &QAction::triggered, this, [this] { addTasks(false); });
}

void DiscsPage::connectAll()
{
    DiscLibrary &library = m_session.library;
    connect(m_album, &AlbumPage::areasChosen, this, [this, &library](const QList<int> &types) {
        library.chooseAreas(m_ids.first(), types);
    });
    connect(m_album, &AlbumPage::readAgainRequested, this, [this, &library] { library.readAgain(m_ids.first()); });
    connect(m_album, &AlbumPage::closeRequested, this, &DiscsPage::close);

    TrackTable *tracks = m_album->tracks();
    connect(tracks, &TrackTable::ticked, this, [this, &library](int row, bool isChosen) {
        library.chooseTrack(m_ids.first(), row, isChosen);
    });
    connect(tracks, &TrackTable::allTicked, this, &DiscsPage::tickAll);
    connect(tracks, &TrackTable::playRequested, this, [this](int row) {
        m_session.discPlayer.play(m_ids.first(), row);
    });
    connect(tracks, &TrackTable::toggleRequested, this, [this] {
        if (m_session.player.state() == Player::State::Playing)
            m_session.player.pause();
        else
            m_session.player.play();
    });

    connect(m_convertStrip, &ConvertStrip::settingsRequested, this, &DiscsPage::editSettings);
    connect(m_convertStrip, &ConvertStrip::copyRequested, this, &DiscsPage::copyDisc);
    connect(m_convertStrip, &ConvertStrip::addRequested, m_add, &QAction::trigger);
    connect(m_convertStrip, &ConvertStrip::convertRequested, m_convert, &QAction::trigger);
    connect(m_copyStrip, &CopyStrip::cancelRequested, &m_session.copier, &DiscCopier::cancel);

    connect(&library, &QAbstractItemModel::dataChanged, this, [this, &library](const QModelIndex &index) {
        if (m_ids.contains(library.at(index.row()).id))
            refreshSoon();
    });
    connect(&m_session.discPlayer, &DiscPlayer::trackChanged, this, &DiscsPage::refreshPlaying);
    connect(&m_session.player, &Player::stateChanged, this, &DiscsPage::refreshPlaying);
    connect(&m_session.copier, &DiscCopier::progressChanged, this, &DiscsPage::refreshCopy);
    connect(&m_session.copier, &DiscCopier::started, this, &DiscsPage::refresh);
    connect(&m_session.copier, &DiscCopier::finished, this, &DiscsPage::refresh);
}

void DiscsPage::fillFileMenu(QMenu *menu)
{
    menu->addActions({m_copy, m_close});
    menu->addSeparator();
    menu->addAction(m_editSettings);
}

void DiscsPage::fillEditMenu(QMenu *menu)
{
    menu->addActions({m_tickAll, m_untickAll});
}

void DiscsPage::fillConvertMenu(QMenu *menu)
{
    menu->addActions({m_convert, m_add});
}

/* === What is shown === */

void DiscsPage::setAlbums(const QList<int> &ids)
{
    m_ids = ids;
    refreshSoon();
}

/** A folder can have thousands of files. The list of their albums does not follow each one that is read. */
void DiscsPage::refreshSoon()
{
    if (m_ids.size() < 2 || !m_session.library.isReading())
        refresh();
    else if (!m_later.isActive())
        m_later.start();
}

QList<const Album *> DiscsPage::shownAlbums() const
{
    QList<const Album *> albums;
    for (const int id : m_ids) {
        if (const Album *album = m_session.library.album(id))
            albums << album;
    }
    return albums;
}

const Album *DiscsPage::readyAlbum() const
{
    const Album *album = m_ids.size() == 1 ? m_session.library.album(m_ids.first()) : nullptr;
    return album && album->state == Album::Ready ? album : nullptr;
}

void DiscsPage::refresh()
{
    const QList<const Album *> albums = shownAlbums();
    if (albums.size() == 1)
        m_album->showAlbum(*albums.first());
    else if (!albums.isEmpty())
        m_selection->showAlbums(albums);
    m_pages->setCurrentWidget(albums.size() == 1 ? static_cast<QWidget *>(m_album) : m_selection);

    const Album *album = readyAlbum();
    bool canClose = !albums.isEmpty();
    for (const Album *each : albums)
        canClose = canClose && !m_session.isCopied(*each);
    m_close->setEnabled(canClose);
    m_copy->setEnabled(album && album->disc().sourceType == DSDPIPE_SOURCE_SACD && !m_session.copier.isCopying());
    m_tickAll->setEnabled(album);
    m_untickAll->setEnabled(album);
    refreshPlaying();
    refreshStrip();
    refreshCopy();
    emit changed();
}

void DiscsPage::refreshPlaying()
{
    const bool isShown = m_ids.size() == 1 && m_ids.first() == m_session.discPlayer.albumId()
        && m_session.player.state() != Player::State::Stopped;
    m_album->tracks()->setPlaying(isShown ? m_session.discPlayer.shownTrack() : -1,
                                  m_session.player.state() == Player::State::Paused);
}

void DiscsPage::refreshStrip()
{
    int ready = 0;
    int reading = 0;
    bool canCopy = false;
    quint64 bytes = 0;
    bool isUpperBound = false;
    bool hasTracks = false;
    const QList<const Album *> albums = shownAlbums();
    for (const Album *album : albums) {
        reading += album->state == Album::Reading;
        if (album->state != Album::Ready)
            continue;
        ++ready;
        canCopy = album->isDisc() && albums.size() == 1 && !m_session.copier.isCopying();
        const QList<DsdPipeParameters> tasks = album->tasks(m_settings);
        hasTracks = hasTracks || !tasks.isEmpty();
        for (const DsdPipeParameters &task : tasks) {
            const DsdPipeParameters::OutputSize size = task.outputSize();
            bytes += size.bytes;
            isUpperBound = isUpperBound || size.upperBound;
        }
    }

    const bool hasFormat = m_settings.outputFormats != DSD_FORMAT_NONE;
    QString problem;
    if (!hasFormat)
        problem = tr("Choose at least one output format.");
    else if (m_settings.outputDir.isEmpty())
        problem = tr("Choose an output folder.");
    else if (reading > 0)
        problem = tr("Reading...");
    else if (!hasTracks)
        problem = tr("No tracks are selected.");

    const QString size = bytes == 0 ? tr("small files only")
        : isUpperBound ? tr("at most %1").arg(Formatting::size(bytes)) : Formatting::size(bytes);
    m_convertStrip->setVisible(ready > 0);
    m_convertStrip->setCopyOffered(canCopy);
    m_convertStrip->setAlbumCount(ready);
    m_convertStrip->setFormats(hasFormat ? m_settings.formatSummary() : tr("No output format"));
    m_convertStrip->setDetail(problem.isEmpty()
                                  ? tr("%1, in %2").arg(size, QDir::toNativeSeparators(m_settings.outputDir))
                                  : problem,
                              problem.isEmpty());
    const bool canConvert = ready > 0 && problem.isEmpty();
    m_convert->setEnabled(canConvert);
    m_add->setEnabled(canConvert);
}

void DiscsPage::refreshCopy()
{
    const Album *album = readyAlbum();
    const DiscCopier &copier = m_session.copier;
    m_copyStrip->setVisible(album && m_session.isCopied(*album));
    if (!m_copyStrip->isVisibleTo(this))
        return;
    const DiscCopier::Progress &progress = copier.progress();
    QStringList parts;
    if (copier.isCancelling()) {
        parts << tr("Cancelling...");
    } else if (progress.bytesTotal == 0) {
        parts << tr("Connecting...");
    } else {
        parts << tr("%1 of %2").arg(Formatting::size(progress.bytesDone), Formatting::size(progress.bytesTotal));
        if (progress.bytesPerSecond > 0.0)
            parts << Formatting::transferRate(progress.bytesPerSecond);
        parts << tr("%1 elapsed").arg(Formatting::duration(progress.seconds));
        if (progress.secondsLeft >= 0.0)
            parts << tr("%1 left").arg(Formatting::duration(progress.secondsLeft));
    }
    QString detail = parts.join(QStringLiteral(" · "));
    if (album->copy)
        detail = tr("%1. You can listen and convert already.").arg(detail);
    m_copyStrip->setProgress(tr("Copying to %1").arg(QDir::toNativeSeparators(copier.path())),
                             progress.percent(), detail, !copier.isCancelling());
}

/* === Commands === */

bool DiscsPage::canPlay() const
{
    return readyAlbum() != nullptr;
}

void DiscsPage::startPlaying()
{
    if (canPlay())
        m_session.discPlayer.play(m_ids.first(), 0);
}

void DiscsPage::close()
{
    const QList<int> ids = m_ids;       /* The selection changes with each album that is closed */
    m_session.library.close(ids);
}

void DiscsPage::tickAll(bool isChosen)
{
    m_session.library.chooseAllTracks(m_ids.first(), isChosen);
}

void DiscsPage::editSettings()
{
    DsdPipeParameters example;
    const QList<const Album *> albums = shownAlbums();
    for (const Album *album : albums) {
        if (!example.area() && album->state == Album::Ready)
            example = album->tasks(m_settings).value(0);
    }
    OutputDialog dialog(example, this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    m_settings = OutputSettings::load();
    refreshStrip();
}

void DiscsPage::copyDisc()
{
    const Album *album = readyAlbum();
    const int id = album->id;
    const QString source = album->path();
    CopyDialog dialog(album->disc(), this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    if (dialog.path() == source) {
        QMessageBox::warning(this, dialog.windowTitle(), tr("A file cannot be copied to itself."));
        return;
    }
    m_session.copyAlbum(id, dialog.path());
    refresh();
}

void DiscsPage::addTasks(bool startsNow)
{
    QList<DsdPipeParameters> tasks;
    const QList<const Album *> albums = shownAlbums();
    for (const Album *album : albums) {
        if (album->state == Album::Ready)
            tasks << album->tasks(m_settings);
    }
    if (!leaveOutDuplicates(&tasks))
        return;
    m_session.queue.add(tasks);
    if (startsNow)
        m_session.queue.start();
}

bool DiscsPage::leaveOutDuplicates(QList<DsdPipeParameters> *tasks)
{
    const auto isPending = [this](const DsdPipeParameters &task) {
        return m_session.queue.isPending(task);
    };
    QStringList names;
    for (const DsdPipeParameters &task : std::as_const(*tasks)) {
        const QString title = task.disc.title.isEmpty() ? DiscSource::name(task.source) : task.disc.title;
        if (isPending(task) && !names.contains(title))
            names << title;
    }
    if (names.isEmpty())
        return true;

    const bool areAll = std::all_of(tasks->cbegin(), tasks->cend(), isPending);
    QMessageBox question(QMessageBox::Question, tr("Already in the Queue"),
                         names.size() == 1
                             ? tr("\"%1\" is already in the queue and is not converted yet.").arg(names.first())
                             : tr("These albums are already in the queue and are not converted yet:\n%1")
                                   .arg(names.join(QLatin1Char('\n'))),
                         QMessageBox::Cancel, this);
    question.setTextFormat(Qt::PlainText);
    QPushButton *addAgain = question.addButton(tr("Add Again"), QMessageBox::AcceptRole);
    QPushButton *leaveOut = areAll ? nullptr : question.addButton(tr("Leave Out"), QMessageBox::DestructiveRole);
    question.setDefaultButton(QMessageBox::Cancel);
    question.exec();
    if (leaveOut && question.clickedButton() == leaveOut) {
        tasks->removeIf(isPending);
        return true;
    }
    return question.clickedButton() == addAgain;
}
