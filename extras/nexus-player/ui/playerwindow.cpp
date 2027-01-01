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
#include "theme.h"
#include "trackdelegate.h"
#include "widgets.h"

#include <QAction>
#include <QActionGroup>
#include <QDragEnterEvent>
#include <QFileDialog>
#include <QFontDatabase>
#include <QLabel>
#include <QListView>
#include <QMenu>
#include <QMimeData>
#include <QShortcut>
#include <QToolButton>
#include <QVBoxLayout>

#include <functional>

using Icons::Shape;

namespace {

constexpr int ERROR_MS = 6000;
constexpr qint64 SEEK_STEP_MS = 5000;
constexpr double VOLUME_STEP = 0.1;
constexpr int VOLUME_RANGE = 100;
constexpr int MENU_BAR_HEIGHT = 40;
constexpr int SEEK_ROW_HEIGHT = 28;
constexpr int CONTROLS_HEIGHT = 56;

QString createStyleSheet()
{
    return QStringLiteral(R"(
        #content { background: %5; }
        #panel { background: %7; }
        QLabel { color: %6; }
        QToolButton { color: %1; background: transparent; border: none; border-radius: %2px; }
        QToolButton:hover { background: rgba(255, 255, 255, 12); }
        QToolButton:pressed, QToolButton:open { background: rgba(255, 255, 255, 20); }
        QToolButton[popupMode="2"], #areaChoice QToolButton { padding: 6px 12px; font-size: 12px; }
        QToolButton[popupMode="2"]:hover, QToolButton[popupMode="2"]:open, #areaChoice QToolButton:hover { color: %3; }
        QToolButton::menu-indicator { image: none; }
        #areaChoice QToolButton { border: 1px solid %4; }
        #areaChoice QToolButton:checked { color: %5; background: %3; border-color: %3; }
        QMenu { background: %7; border: 1px solid %3; padding: 4px 1px; }
        QMenu::item { color: %1; padding: 7px 24px 7px 12px; min-width: 164px; font-size: 13px; }
        QMenu::item:selected { color: %3; background: rgba(255, 255, 255, 15); }
        QMenu::item:checked { color: %3; }
        QMenu::indicator { width: 0; }
        QMenu::separator { height: 1px; background: %4; margin: 4px 1px; }
        QToolTip { color: %1; background: %7; border: 1px solid %4; }
        QScrollBar:vertical { width: 8px; background: transparent; }
        QScrollBar::handle:vertical { background: %4; border-radius: 4px; min-height: 32px; }
        QScrollBar::add-line, QScrollBar::sub-line { height: 0; }
        QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }
        #error { color: white; background: %8; border-radius: %2px; }
    )").arg(Theme::TEXT.name()).arg(Theme::RADIUS)
        .arg(Theme::ACCENT.name(), Theme::LINE.name(), Theme::BACKGROUND.name(), Theme::MUTED.name(),
             Theme::PANEL.name(), Theme::ERROR_BACKGROUND.name());
}

/** A strip over the whole width of the window */
QWidget *createPanel(int height, int margin, int spacing)
{
    auto *panel = new QWidget;
    panel->setFixedHeight(height);
    panel->setObjectName(QStringLiteral("panel"));
    auto *layout = new QHBoxLayout(panel);
    layout->setContentsMargins(margin, 0, margin, 0);
    layout->setSpacing(spacing);
    return panel;
}

QToolButton *createButton(QAction *action)
{
    auto *button = new QToolButton;
    button->setDefaultAction(action);
    button->setAutoRaise(true);             /* For the colour of the icon under the mouse */
    button->setFocusPolicy(Qt::NoFocus);    /* The keys are for the player */
    return button;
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
    : QWidget(parent)
    , m_controller(controller)
{
    resize(960, 600);
    setMinimumSize(640, 420);
    setAcceptDrops(true);
    createActions();
    createShortcuts();

    m_content = new QWidget;
    m_content->setObjectName(QStringLiteral("content"));
    m_content->setStyleSheet(createStyleSheet());

    m_hint = new HintButton;
    m_hint->setFont(Theme::sized(font(), 14));
    connect(m_hint, &QAbstractButton::clicked, this, &PlayerWindow::openFiles);

    auto *content = new QVBoxLayout(m_content);
    content->setContentsMargins(0, 0, 0, 0);
    content->setSpacing(0);
    content->addWidget(createMenuBar());
    content->addWidget(m_hint, 1);
    content->addWidget(createAlbum(), 1);
    content->addWidget(createSeekRow());
    content->addWidget(createControls());

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(m_content);

    m_error = new QLabel(m_content);
    m_error->setObjectName(QStringLiteral("error"));
    m_error->setFont(Theme::sized(font(), 13));
    m_error->setTextFormat(Qt::PlainText);
    m_error->setWordWrap(true);
    m_error->setAlignment(Qt::AlignCenter);
    m_error->setMargin(10);
    m_error->hide();
    m_errorTimer.setSingleShot(true);
    m_errorTimer.setInterval(ERROR_MS);
    connect(&m_errorTimer, &QTimer::timeout, m_error, &QWidget::hide);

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
    const auto add = [this](const QString &text, const QKeySequence &key, auto action) {
        auto *created = new QAction(text, this);
        created->setShortcut(key);
        connect(created, &QAction::triggered, this, action);
        addAction(created);
        return created;
    };
    m_openFiles = add(tr("Open Files..."), QKeySequence::Open, &PlayerWindow::openFiles);
    m_openFolder = add(tr("Open Folder..."), {}, &PlayerWindow::openFolder);
    m_quit = add(tr("Quit"), Qt::CTRL | Qt::Key_Q, &QWidget::close);
    m_play = add(tr("Play"), Qt::Key_Space, &PlayerWindow::togglePlaying);
    m_stop = add(tr("Stop"), {}, [this] { m_controller.stop(); });
    m_previous = add(tr("Previous Track"), Qt::CTRL | Qt::Key_Left, [this] { m_controller.previous(); });
    m_next = add(tr("Next Track"), Qt::CTRL | Qt::Key_Right, [this] { m_controller.next(); });
    m_stop->setIcon(Icons::icon(Shape::Stop, Theme::BUTTON, Theme::TEXT));
    m_previous->setIcon(Icons::icon(Shape::Previous, Theme::BUTTON, Theme::TEXT));
    m_next->setIcon(Icons::icon(Shape::Next, Theme::BUTTON, Theme::TEXT));

    m_stereo = add(tr("Stereo"), {}, [this] { m_controller.setMultichannel(false); });
    m_multichannel = add(tr("Multichannel"), {}, [this] { m_controller.setMultichannel(true); });
    auto *areas = new QActionGroup(this);
    for (QAction *area : {m_stereo, m_multichannel}) {
        area->setCheckable(true);
        areas->addAction(area);
    }
}

/** Those without an action */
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

QWidget *PlayerWindow::createMenuBar()
{
    QWidget *bar = createPanel(MENU_BAR_HEIGHT, 12, 2);
    const auto add = [bar](const QString &text) {
        auto *button = new QToolButton;
        button->setText(text + QStringLiteral("  \u25be"));
        button->setFocusPolicy(Qt::NoFocus);
        button->setPopupMode(QToolButton::InstantPopup);
        auto *menu = new QMenu(button);
        button->setMenu(menu);
        bar->layout()->addWidget(button);
        return menu;
    };
    QMenu *file = add(tr("File"));
    file->addActions({m_openFiles, m_openFolder});
    file->addSeparator();
    file->addAction(m_quit);

    m_deviceMenu = add(tr("Audio Device"));
    connect(m_deviceMenu, &QMenu::aboutToShow, this, &PlayerWindow::fillDeviceMenu);
    /* Later, because the signal can come from an item of this menu */
    connect(&m_controller, &PlayerController::audioDevicesChanged, this, &PlayerWindow::fillDeviceMenu,
            Qt::QueuedConnection);

    m_dsdMenu = add(tr("DSD Output"));
    m_dsdMenu->setObjectName(QStringLiteral("dsdMenu"));
    connect(m_dsdMenu, &QMenu::aboutToShow, this, [this] {
        m_controller.updateDsdOutputs();
        fillDsdMenu();
    });
    static_cast<QHBoxLayout *>(bar->layout())->addStretch();
    return bar;
}

QWidget *PlayerWindow::createAlbum()
{
    m_tracks = new QListView;
    m_tracks->setObjectName(QStringLiteral("tracks"));
    m_tracks->setAccessibleName(tr("Tracks"));
    m_tracks->setModel(m_controller.tracks());
    m_tracks->setItemDelegate(new TrackDelegate(m_tracks));
    m_tracks->setFrameShape(QFrame::NoFrame);
    m_tracks->viewport()->setAutoFillBackground(false);
    m_tracks->viewport()->setAttribute(Qt::WA_Hover);
    m_tracks->setSelectionMode(QAbstractItemView::NoSelection);
    m_tracks->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_tracks->setFocusPolicy(Qt::NoFocus);      /* The arrow keys are for the player */
    m_tracks->setResizeMode(QListView::Adjust);
    m_tracks->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_tracks->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    connect(m_tracks, &QListView::doubleClicked, this,
            [this](const QModelIndex &index) { m_controller.playTrack(index.row()); });

    m_album = new QWidget;
    auto *layout = new QHBoxLayout(m_album);
    layout->setContentsMargins(20, 20, 20, 20);
    layout->setSpacing(24);
    layout->addWidget(createDetails());
    layout->addWidget(m_tracks, 1);
    return m_album;
}

QWidget *PlayerWindow::createDetails()
{
    m_details = new QWidget;
    auto *layout = new QVBoxLayout(m_details);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(6);

    m_cover = new CoverView;
    layout->addWidget(m_cover, 1);          /* Smaller if the texts need the room */
    layout->addSpacing(8);

    const auto add = [this, layout](int pixels, bool isBold, int lines, const QColor &color) {
        auto *label = new ElidedLabel(lines, color);
        label->setFont(Theme::sized(font(), pixels, isBold));
        layout->addWidget(label);
        return label;
    };
    m_title = add(18, true, 3, Theme::TEXT);
    m_artist = add(14, false, 2, Theme::TEXT);
    m_published = add(12, false, 2, Theme::MUTED);
    m_format = add(12, false, 2, Theme::MUTED);
    m_output = add(12, false, 2, Theme::MUTED);

    m_areaChoice = new QWidget;
    m_areaChoice->setObjectName(QStringLiteral("areaChoice"));
    auto *choice = new QHBoxLayout(m_areaChoice);
    choice->setContentsMargins(0, 8, 0, 0);
    choice->setSpacing(6);
    choice->addWidget(createButton(m_stereo));
    choice->addWidget(createButton(m_multichannel));
    choice->addStretch();
    layout->addWidget(m_areaChoice);
    layout->addStretch();
    return m_details;
}

QWidget *PlayerWindow::createSeekRow()
{
    const auto createTime = [] {
        auto *label = new QLabel;
        label->setFont(Theme::sized(QFontDatabase::systemFont(QFontDatabase::FixedFont), 11));
        return label;
    };
    m_position = createTime();
    m_duration = createTime();
    m_seekBar = new JumpSlider(JumpSlider::Handle::UnderMouse);
    m_seekBar->setObjectName(QStringLiteral("seekBar"));
    m_seekBar->setAccessibleName(tr("Position"));
    m_seekBar->setSingleStep(2000);
    connect(m_seekBar, &JumpSlider::moved, this, [this](int value) { m_controller.seek(value); });
    connect(m_seekBar, &QSlider::sliderReleased, this, &PlayerWindow::showPosition);

    QWidget *row = createPanel(SEEK_ROW_HEIGHT, 12, 10);
    auto *layout = static_cast<QHBoxLayout *>(row->layout());
    layout->addWidget(m_position);
    layout->addWidget(m_seekBar, 1);
    layout->addWidget(m_duration);
    return row;
}

QWidget *PlayerWindow::createControls()
{
    QWidget *row = createPanel(CONTROLS_HEIGHT, 16, 8);
    auto *layout = static_cast<QHBoxLayout *>(row->layout());
    for (QAction *action : {m_stop, m_previous, m_play, m_next}) {
        QToolButton *button = createButton(action);
        button->setToolButtonStyle(Qt::ToolButtonIconOnly);
        button->setFixedSize(38, 38);
        button->setIconSize(action == m_play ? QSize(26, 26) : QSize(20, 20));
        layout->addWidget(button);
    }
    layout->addStretch();

    m_speaker = new QLabel;
    m_volume = new JumpSlider(JumpSlider::Handle::Always);
    m_volume->setObjectName(QStringLiteral("volume"));
    m_volume->setAccessibleName(tr("Volume"));
    m_volume->setRange(0, VOLUME_RANGE);
    m_volume->setSingleStep(2);
    m_volume->setFixedWidth(120);
    connect(m_volume, &JumpSlider::moved, this,
            [this](int value) { m_controller.setVolume(double(value) / VOLUME_RANGE); });
    layout->addWidget(m_speaker);
    layout->addWidget(m_volume);
    return row;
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

void PlayerWindow::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    const int width = qMin(280, this->width() * 32 / 100);
    const int middle = height() - MENU_BAR_HEIGHT - SEEK_ROW_HEIGHT - CONTROLS_HEIGHT;
    m_details->setFixedWidth(width);
    m_cover->setMaximumHeight(qMin(width, middle / 2));
    placeError();
}

/* === What the player does === */

void PlayerWindow::refresh()
{
    const bool hasMedia = m_controller.hasMedia();
    const bool isPlaying = m_controller.isPlaying();

    m_play->setText(isPlaying ? tr("Pause") : tr("Play"));
    m_play->setIcon(Icons::icon(isPlaying ? Shape::Pause : Shape::Play, Theme::ACCENT, Theme::ACCENT));
    m_play->setEnabled(hasMedia);
    m_stop->setEnabled(m_controller.isActive());
    m_previous->setEnabled(hasMedia);
    m_next->setEnabled(m_controller.hasNext());
    m_seekBar->setEnabled(hasMedia);
    (m_controller.isMultichannel() ? m_multichannel : m_stereo)->setChecked(true);
    m_areaChoice->setVisible(m_controller.hasAreaChoice());

    m_hint->setVisible(!hasMedia);
    m_hint->setText(m_controller.isLoading()
                        ? tr("Reading files...")
                        : tr("Drop SACD images, DSF or DSDIFF files here, or click to open them"));

    const PlayerController::AlbumDetails &album = m_controller.album();
    setWindowTitle(hasMedia ? tr("%1 – Nexus Player").arg(album.title) : tr("Nexus Player"));
    m_album->setVisible(hasMedia);
    m_cover->setCover(album.cover);
    const auto show = [](ElidedLabel *label, const QString &text) {
        label->setText(text);
        label->setVisible(!text.isEmpty());
    };
    const QString output = m_controller.output();
    show(m_title, album.title);
    show(m_artist, album.artist);
    show(m_published, album.published);
    show(m_format, album.format);
    show(m_output, output.isEmpty() ? QString() : tr("Plays at %1").arg(output));
    showVolume();
}

void PlayerWindow::showTrack()
{
    refresh();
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
    m_speaker->setPixmap(Icons::icon(Shape::Speaker, Theme::TEXT, Theme::TEXT)
                             .pixmap(QSize(20, 20), devicePixelRatio(),
                                     isFixed || m_controller.volume() <= 0.0 ? QIcon::Disabled : QIcon::Normal));
}

void PlayerWindow::showError(const QString &message)
{
    m_error->setText(message);
    placeError();
    m_error->show();
    m_error->raise();
    m_errorTimer.start();
}

void PlayerWindow::placeError()
{
    const int wanted = m_error->fontMetrics().horizontalAdvance(m_error->text()) + 2 * m_error->margin() + 12;
    const int width = qMin(wanted, this->width() - 32);
    const int height = m_error->heightForWidth(width);
    m_error->setGeometry((this->width() - width) / 2,
                         this->height() - CONTROLS_HEIGHT - SEEK_ROW_HEIGHT - 8 - height, width, height);
}
