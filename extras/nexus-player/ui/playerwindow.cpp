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

#include "playerwindow.h"
#include "formatting.h"
#include "icons.h"
#include "playercontroller.h"
#include "widgets.h"

#include <QAction>
#include <QActionGroup>
#include <QDragEnterEvent>
#include <QFileDialog>
#include <QHeaderView>
#include <QMenuBar>
#include <QMimeData>
#include <QShortcut>
#include <QSplitter>
#include <QStatusBar>
#include <QToolBar>
#include <QToolButton>
#include <QTreeView>
#include <QVBoxLayout>

#include <functional>

using Icons::Shape;

namespace {

const QColor GREEN(0x27, 0xae, 0x60);
const QColor BLUE(0x34, 0x98, 0xdb);
const QColor SLATE(0x56, 0x65, 0x79);

constexpr int ERROR_MS = 6000;
constexpr qint64 SEEK_STEP_MS = 5000;
constexpr double VOLUME_STEP = 0.1;
constexpr int VOLUME_RANGE = 100;

/** Texts that are there, in one line */
QString separated(QStringList parts)
{
    parts.removeAll(QString());
    return parts.join(QStringLiteral("   ·   "));
}

/**
 * Offer one choice out of a list
 * @param chosen Index in names, or -1 for the first item
 */
void fillMenu(QMenu *menu, const QString &firstText, const QStringList &names, int chosen,
              const std::function<void(int)> &choose)
{
    menu->clear();
    delete menu->findChild<QActionGroup *>(QString(), Qt::FindDirectChildrenOnly);
    auto *group = new QActionGroup(menu);
    const auto add = [&](const QString &text, int index) {
        /* The system can have an "&" in the name of a device */
        QAction *action = menu->addAction(index < 0 ? text : QString(text).replace(QLatin1Char('&'), QLatin1String("&&")));
        action->setCheckable(true);
        action->setChecked(index == chosen);
        group->addAction(action);
        QObject::connect(action, &QAction::triggered, menu, [choose, index] { choose(index); });
    };
    add(firstText, -1);
    menu->addSeparator();
    for (int i = 0; i < names.size(); ++i)
        add(names.at(i), i);
}

} // namespace

PlayerWindow::PlayerWindow(PlayerController &controller, QWidget *parent)
    : QMainWindow(parent)
    , m_controller(controller)
{
    resize(1080, 700);
    setMinimumSize(640, 400);
    setAcceptDrops(true);
    setContextMenuPolicy(Qt::NoContextMenu);    /* It would hide the toolbar for good */

    createActions();
    createMenus();
    createToolBar();
    createStatusBar();
    createShortcuts();

    auto *splitter = new QSplitter(Qt::Vertical);
    splitter->addWidget(createTrackList());
    splitter->addWidget(createDetails());
    splitter->setStretchFactor(0, 1);
    splitter->setChildrenCollapsible(false);
    splitter->setSizes({height() - 170, 170});

    m_error = new QLabel;
    m_error->setObjectName(QStringLiteral("error"));
    m_error->setTextFormat(Qt::PlainText);
    m_error->setWordWrap(true);
    m_error->setAlignment(Qt::AlignCenter);
    m_error->setMargin(8);
    m_error->setAutoFillBackground(true);
    m_error->setBackgroundRole(QPalette::ToolTipBase);
    m_error->setForegroundRole(QPalette::ToolTipText);
    m_error->hide();
    m_errorTimer.setSingleShot(true);
    m_errorTimer.setInterval(ERROR_MS);
    connect(&m_errorTimer, &QTimer::timeout, m_error, &QWidget::hide);

    auto *central = new QWidget;
    auto *layout = new QVBoxLayout(central);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(splitter, 1);
    layout->addWidget(m_error);
    setCentralWidget(central);

    for (const auto changed : {&PlayerController::playingChanged, &PlayerController::loadingChanged,
                               &PlayerController::playlistChanged, &PlayerController::albumChanged,
                               &PlayerController::outputChanged})
        connect(&m_controller, changed, this, &PlayerWindow::refresh);
    connect(&m_controller, &PlayerController::trackChanged, this, &PlayerWindow::showTrack);
    connect(&m_controller, &PlayerController::positionChanged, this, &PlayerWindow::showPosition);
    connect(&m_controller, &PlayerController::volumeChanged, this, &PlayerWindow::showVolume);
    connect(&m_controller, &PlayerController::errorOccurred, this, &PlayerWindow::showError);
    showTrack();
}

/* === Parts of the window === */

void PlayerWindow::createActions()
{
    const auto add = [this](const QString &text, const QIcon &icon, const QKeySequence &key, auto action) {
        auto *created = new QAction(icon, text, this);
        created->setShortcut(key);
        connect(created, &QAction::triggered, this, action);
        return created;
    };
    m_openFiles = add(tr("Open &Files..."), Icons::badge(Shape::Plus, GREEN), QKeySequence::Open,
                      &PlayerWindow::openFiles);
    m_openFolder = add(tr("Open F&older..."), Icons::plain(Shape::Folder, BLUE), {}, &PlayerWindow::openFolder);
    m_play = add(tr("&Play"), Icons::badge(Shape::Play, BLUE), Qt::Key_Space, &PlayerWindow::togglePlaying);
    m_stop = add(tr("&Stop"), Icons::badge(Shape::Stop, SLATE), {}, [this] { m_controller.stop(); });
    m_previous = add(tr("P&revious Track"), Icons::badge(Shape::Previous, SLATE), Qt::CTRL | Qt::Key_Left,
                     [this] { m_controller.previous(); });
    m_previous->setIconText(tr("Previous"));
    m_next = add(tr("&Next Track"), Icons::badge(Shape::Next, SLATE), Qt::CTRL | Qt::Key_Right,
                 [this] { m_controller.next(); });
    m_next->setIconText(tr("Next"));

    m_stereo = add(tr("S&tereo"), Icons::badge(QStringLiteral("2ch"), SLATE), {},
                   [this] { m_controller.setMultichannel(false); });
    m_multichannel = add(tr("&Multichannel"), Icons::badge(QStringLiteral("Mch"), SLATE), {},
                         [this] { m_controller.setMultichannel(true); });
    auto *areas = new QActionGroup(this);
    for (QAction *area : {m_stereo, m_multichannel}) {
        area->setCheckable(true);
        areas->addAction(area);
    }
}

void PlayerWindow::createMenus()
{
    QMenu *file = menuBar()->addMenu(tr("&File"));
    file->addActions({m_openFiles, m_openFolder});
    file->addSeparator();
    QAction *exit = file->addAction(tr("E&xit"));
    exit->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Q));
    exit->setMenuRole(QAction::QuitRole);
    connect(exit, &QAction::triggered, this, &QWidget::close);

    QMenu *playback = menuBar()->addMenu(tr("&Playback"));
    playback->addActions({m_play, m_stop, m_previous, m_next});
    playback->addSeparator();
    playback->addActions({m_stereo, m_multichannel});

    /* Filled from the start, because macOS does not open an empty menu */
    m_deviceMenu = menuBar()->addMenu(tr("&Audio Device"));
    fillDeviceMenu();
    connect(m_deviceMenu, &QMenu::aboutToShow, this, &PlayerWindow::fillDeviceMenu);
    /* Later, because the signal can come from an item of this menu */
    connect(&m_controller, &PlayerController::audioDevicesChanged, this, &PlayerWindow::fillDeviceMenu,
            Qt::QueuedConnection);

    m_dsdMenu = menuBar()->addMenu(tr("&DSD Output"));
    m_dsdMenu->setObjectName(QStringLiteral("dsdMenu"));
    fillDsdMenu();
    connect(m_dsdMenu, &QMenu::aboutToShow, this, [this] {
        m_controller.updateDsdOutputs();
        fillDsdMenu();
    });
}

void PlayerWindow::createToolBar()
{
    QToolBar *bar = addToolBar(QString());
    bar->setMovable(false);
    bar->setIconSize(QSize(22, 22));
    bar->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
    bar->addActions({m_openFiles, m_openFolder});
    bar->addSeparator();
    bar->addActions({m_previous, m_play, m_stop, m_next});
    bar->addSeparator();
    bar->addActions({m_stereo, m_multichannel});

    /* The other buttons stay where they are when the text changes */
    QWidget *play = bar->widgetForAction(m_play);
    int width = 0;
    for (const QString &text : {tr("&Play"), tr("&Pause")}) {
        m_play->setText(text);
        width = qMax(width, play->sizeHint().width());
    }
    play->setMinimumWidth(width);
}

void PlayerWindow::createStatusBar()
{
    m_output = new ElidedLabel;
    m_speaker = new QLabel;
    m_volume = new JumpSlider;
    m_volume->setObjectName(QStringLiteral("volume"));
    m_volume->setAccessibleName(tr("Volume"));
    m_volume->setRange(0, VOLUME_RANGE);
    m_volume->setSingleStep(2);
    m_volume->setFixedWidth(130);
    connect(m_volume, &JumpSlider::moved, this,
            [this](int value) { m_controller.setVolume(double(value) / VOLUME_RANGE); });

    statusBar()->setSizeGripEnabled(false);
    statusBar()->addWidget(m_output, 1);
    statusBar()->addPermanentWidget(m_speaker);
    statusBar()->addPermanentWidget(m_volume);
}

/** Those that are not in a menu */
void PlayerWindow::createShortcuts()
{
    const auto add = [this](Qt::Key key, auto action) {
        connect(new QShortcut(key, this), &QShortcut::activated, this, action);
    };
    const auto seek = [this](qint64 step) {
        m_controller.seek(qBound<qint64>(0, m_controller.position() + step, m_controller.duration()));
    };
    const auto changeVolume = [this](double step) {
        if (!m_controller.isVolumeFixed())
            m_controller.setVolume(m_controller.volume() + step);
    };
    add(Qt::Key_Left, [seek] { seek(-SEEK_STEP_MS); });
    add(Qt::Key_Right, [seek] { seek(SEEK_STEP_MS); });
    add(Qt::Key_Down, [changeVolume] { changeVolume(-VOLUME_STEP); });
    add(Qt::Key_Up, [changeVolume] { changeVolume(VOLUME_STEP); });
}

QWidget *PlayerWindow::createTrackList()
{
    m_tracks = new QTreeView;
    m_tracks->setObjectName(QStringLiteral("tracks"));
    m_tracks->setModel(m_controller.tracks());
    m_tracks->setRootIsDecorated(false);
    m_tracks->setUniformRowHeights(true);
    m_tracks->setAlternatingRowColors(true);
    m_tracks->setIconSize(QSize(12, 12));
    m_tracks->setFocusPolicy(Qt::NoFocus);      /* The arrow keys are for the player */
    m_tracks->setMinimumHeight(100);
    connect(m_tracks, &QTreeView::doubleClicked, this,
            [this](const QModelIndex &index) { m_controller.playTrack(index.row()); });

    QHeaderView *header = m_tracks->header();
    header->setSectionsMovable(false);
    header->setStretchLastSection(false);
    header->setSectionResizeMode(TrackModel::TitleColumn, QHeaderView::Stretch);
    header->resizeSection(TrackModel::NumberColumn, 56);
    header->resizeSection(TrackModel::PerformerColumn, 220);
    header->resizeSection(TrackModel::AlbumColumn, 220);
    header->resizeSection(TrackModel::DurationColumn, 80);

    m_hint = new QToolButton;
    m_hint->setAutoRaise(true);
    m_hint->setFocusPolicy(Qt::NoFocus);
    m_hint->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
    m_hint->setIcon(Icons::plain(Shape::Play, SLATE));
    m_hint->setIconSize(QSize(72, 72));
    connect(m_hint, &QToolButton::clicked, this, &PlayerWindow::openFiles);
    (new QVBoxLayout(m_tracks->viewport()))->addWidget(m_hint, 0, Qt::AlignCenter);
    return m_tracks;
}

QWidget *PlayerWindow::createDetails()
{
    m_cover = new CoverView;
    m_heading = new ElidedLabel;
    QFont bold = m_heading->font();
    bold.setBold(true);
    m_heading->setFont(bold);
    m_trackText = new ElidedLabel;
    m_position = new QLabel;
    m_duration = new QLabel;
    m_seekBar = new JumpSlider;
    m_seekBar->setObjectName(QStringLiteral("seekBar"));
    m_seekBar->setAccessibleName(tr("Position"));
    m_seekBar->setSingleStep(2000);
    connect(m_seekBar, &JumpSlider::moved, this, [this](int value) { m_controller.seek(value); });
    connect(m_seekBar, &QSlider::sliderReleased, this, &PlayerWindow::showPosition);
    m_albumText = new ElidedLabel;
    m_albumText->setForegroundRole(QPalette::PlaceholderText);

    auto *seekRow = new QHBoxLayout;
    seekRow->addWidget(m_position);
    seekRow->addWidget(m_seekBar, 1);
    seekRow->addWidget(m_duration);

    auto *texts = new QVBoxLayout;
    texts->addWidget(m_heading);
    texts->addWidget(m_trackText);
    texts->addLayout(seekRow);
    texts->addWidget(m_albumText);
    texts->addStretch();

    m_album = new QWidget;
    auto *album = new QHBoxLayout(m_album);
    album->setContentsMargins(0, 0, 0, 0);
    album->setSpacing(14);
    album->addWidget(m_cover);
    album->addLayout(texts, 1);

    m_noAlbum = new QLabel(tr("Open files, or drop files and folders on the window. "
                              "The details of the album appear here."));
    m_noAlbum->setFont(bold);
    m_noAlbum->setWordWrap(true);
    m_noAlbum->setAlignment(Qt::AlignLeft | Qt::AlignTop);

    auto *details = new QWidget;
    details->setMinimumHeight(120);
    auto *layout = new QVBoxLayout(details);
    layout->addWidget(m_album);
    layout->addWidget(m_noAlbum);
    return details;
}

/* === What the user does === */

void PlayerWindow::openFiles()
{
    const QList<QUrl> files = QFileDialog::getOpenFileUrls(this, tr("Open Files"), QUrl(),
                                                           m_controller.nameFilters().join(QLatin1String(";;")));
    m_controller.openFiles(files);
}

void PlayerWindow::openFolder()
{
    const QUrl folder = QFileDialog::getExistingDirectoryUrl(this, tr("Open Folder"));
    if (!folder.isEmpty())
        m_controller.openFiles({folder});
}

void PlayerWindow::togglePlaying()
{
    if (m_controller.isPlaying())
        m_controller.pause();
    else
        m_controller.play();
}

void PlayerWindow::fillDeviceMenu()
{
    fillMenu(m_deviceMenu, tr("System Default"), m_controller.audioDevices(), m_controller.audioDeviceIndex(),
             [this](int index) { m_controller.setAudioDevice(index); });
}

void PlayerWindow::fillDsdMenu()
{
    fillMenu(m_dsdMenu, tr("Convert to PCM"), m_controller.dsdOutputs(), m_controller.dsdOutputIndex(),
             [this](int index) { m_controller.setDsdOutput(index); });
}

void PlayerWindow::dragEnterEvent(QDragEnterEvent *event)
{
    if (event->mimeData()->hasUrls())
        event->acceptProposedAction();
}

void PlayerWindow::dropEvent(QDropEvent *event)
{
    m_controller.openFiles(event->mimeData()->urls());
    event->acceptProposedAction();
}

/* === What the player does === */

void PlayerWindow::refresh()
{
    const bool hasMedia = m_controller.hasMedia();
    const bool isPlaying = m_controller.isPlaying();
    const bool isActive = m_controller.isActive();

    m_play->setText(isPlaying ? tr("&Pause") : tr("&Play"));
    m_play->setIcon(Icons::badge(isPlaying ? Shape::Pause : Shape::Play, BLUE));
    m_play->setEnabled(hasMedia);
    m_stop->setEnabled(isActive);
    m_previous->setEnabled(hasMedia);
    m_next->setEnabled(m_controller.hasNext());
    (m_controller.isMultichannel() ? m_multichannel : m_stereo)->setChecked(true);
    m_stereo->setEnabled(m_controller.hasAreaChoice());
    m_multichannel->setEnabled(m_controller.hasAreaChoice());

    m_tracks->setColumnHidden(TrackModel::AlbumColumn, m_controller.albumCount() < 2);
    m_hint->setVisible(!hasMedia);
    m_hint->setText(m_controller.isLoading()
                        ? tr("Reading files...")
                        : tr("Drop SACD images, DSF or DSDIFF files here, or click to open them"));

    const PlayerController::AlbumDetails &album = m_controller.album();
    setWindowTitle(hasMedia ? tr("%1 – Nexus Player").arg(album.title) : tr("Nexus Player"));
    m_album->setVisible(hasMedia);
    m_noAlbum->setVisible(!hasMedia);
    m_cover->setCover(album.cover);
    m_heading->setText(separated({isPlaying ? tr("Playing") : isActive ? tr("Paused") : tr("Stopped"),
                                  album.artist, album.title}));
    m_albumText->setText(separated({album.format, album.published}));
    m_albumText->setVisible(!m_albumText->text().isEmpty());

    const QString output = m_controller.output();
    m_output->setText(m_controller.isLoading() ? tr("Reading files...")
                      : output.isEmpty()       ? QString()
                                               : tr("Plays at %1").arg(output));
    showVolume();
}

void PlayerWindow::showTrack()
{
    refresh();
    m_trackText->setText(m_controller.trackText());
    const QModelIndex track = m_controller.tracks()->index(m_controller.currentTrack(), 0);
    m_tracks->setCurrentIndex(track);
    m_tracks->scrollTo(track);
    m_seekBar->setMaximum(static_cast<int>(qMax<qint64>(1, m_controller.duration())));
    m_duration->setText(formatTime(m_controller.duration()));
    showPosition();
}

void PlayerWindow::showPosition()
{
    /* It stays under the mouse */
    if (!m_seekBar->isSliderDown())
        m_seekBar->setValue(static_cast<int>(m_controller.position()));
    m_position->setText(formatTime(m_seekBar->sliderPosition()));
}

void PlayerWindow::showVolume()
{
    const bool isFixed = m_controller.isVolumeFixed();
    if (!m_volume->isSliderDown())
        m_volume->setValue(qRound(m_controller.volume() * VOLUME_RANGE));
    m_volume->setEnabled(!isFixed);
    m_speaker->setPixmap(Icons::text(Shape::Speaker)
                             .pixmap(QSize(16, 16), devicePixelRatio(),
                                     isFixed || m_controller.volume() <= 0.0 ? QIcon::Disabled : QIcon::Normal));
}

void PlayerWindow::showError(const QString &message)
{
    m_error->setText(message);
    m_error->show();
    m_errorTimer.start();
}

void PlayerWindow::changeEvent(QEvent *event)
{
    QMainWindow::changeEvent(event);
    if (event->type() == QEvent::PaletteChange && m_speaker)
        showVolume();           /* The picture of the speaker has the colour of the text */
}
