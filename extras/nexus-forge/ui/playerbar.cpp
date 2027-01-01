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

#include "playerbar.h"
#include "iconlabel.h"
#include "icons.h"
#include "jumpslider.h"
#include "pipeline/album.h"
#include "pipeline/discplayer.h"
#include "player/player.h"
#include "player/sounddevices.h"
#include "services/formatting.h"
#include "soundmenus.h"
#include "textline.h"

#include <QAction>
#include <QHBoxLayout>
#include <QMenu>
#include <QPainter>
#include <QPushButton>
#include <QToolButton>
#include <QVBoxLayout>

namespace {

constexpr int PLAY_SIZE = 38;
constexpr int VOLUME_RANGE = 100;
constexpr int SOUND_NAME_WIDTH = 150;

/** The round button in the highlight colour */
class PlayButton : public QToolButton
{
public:
    using QToolButton::QToolButton;

protected:
    void paintEvent(QPaintEvent * /*event*/) override
    {
        const QPalette::ColorGroup group = isEnabled() ? QPalette::Active : QPalette::Disabled;
        QColor area = palette().color(group, isEnabled() ? QPalette::Highlight : QPalette::Mid);
        if (isEnabled() && (isDown() || underMouse()))
            area = area.lighter(isDown() ? 90 : 110);
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(hasFocus() ? QPen(palette().color(QPalette::WindowText), 2) : QPen(Qt::NoPen));
        painter.setBrush(area);
        painter.drawEllipse(QRectF(rect()).adjusted(1, 1, -1, -1));
        const int margin = width() / 4;
        const QString name = icon().name();
        Icons::paint(&painter, rect().adjusted(margin, margin, -margin, -margin), name,
                     palette().color(group, isEnabled() ? QPalette::HighlightedText : QPalette::ButtonText));
    }
};

QLabel *createTime(QWidget *parent)
{
    auto *label = new QLabel(Formatting::duration(0.0), parent);
    label->setForegroundRole(QPalette::PlaceholderText);
    /* The seek bar keeps its place while the time gets longer */
    label->setMinimumWidth(label->fontMetrics().horizontalAdvance(QStringLiteral("00:00")));
    return label;
}

} // namespace

PlayerBar::PlayerBar(Player &player, DiscPlayer &discPlayer, SoundDevices &devices, QWidget *parent)
    : QFrame(parent)
    , m_player(player)
    , m_discPlayer(discPlayer)
    , m_devices(devices)
{
    createActions();
    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(20, 10, 14, 10);
    layout->setSpacing(24);
    layout->addLayout(createButtons());
    layout->addLayout(createTrack(), 1);
    layout->addLayout(createSound());

    connect(&m_player, &Player::stateChanged, this, &PlayerBar::refresh);
    connect(&m_player, &Player::formatChanged, this, &PlayerBar::refresh);
    connect(&m_player, &Player::positionChanged, this, &PlayerBar::showPosition);
    connect(&m_discPlayer, &DiscPlayer::trackChanged, this, &PlayerBar::refresh);
    connect(&m_devices, &SoundDevices::audioDevicesChanged, this, &PlayerBar::refresh);
    connect(&m_devices, &SoundDevices::dsdOutputsChanged, this, &PlayerBar::refresh);
    refresh();
}

/* === Parts === */

void PlayerBar::createActions()
{
    const auto create = [this](const QString &icon, const QString &text, const QKeySequence &shortcut,
                               const char *name) {
        auto *action = new QAction(Icons::icon(icon), text, this);
        action->setShortcut(shortcut);
        action->setObjectName(QLatin1String(name));
        return action;
    };
    m_play = create(QStringLiteral("play"), tr("Play"), Qt::CTRL | Qt::Key_P, "play");
    m_stop = create(QStringLiteral("square"), tr("Stop"), {}, "stopPlaying");
    m_previous = create(QStringLiteral("skip-back"), tr("Previous Track"), Qt::CTRL | Qt::Key_Left, "previous");
    m_next = create(QStringLiteral("skip-forward"), tr("Next Track"), Qt::CTRL | Qt::Key_Right, "next");
    connect(m_play, &QAction::triggered, this, &PlayerBar::toggle);
    connect(m_stop, &QAction::triggered, &m_player, &Player::stop);
    connect(m_previous, &QAction::triggered, &m_player, &Player::previous);
    connect(m_next, &QAction::triggered, &m_player, &Player::next);
}

void PlayerBar::fillMenu(QMenu *menu)
{
    menu->addActions({m_play, m_stop, m_previous, m_next});
}

QLayout *PlayerBar::createButtons()
{
    auto *layout = new QHBoxLayout();
    layout->setSpacing(10);
    layout->setContentsMargins(38, 0, 34, 0);
    for (QAction *action : {m_previous, m_play, m_next}) {
        QToolButton *button = action == m_play ? new PlayButton(this) : new QToolButton(this);
        button->setDefaultAction(action);
        button->setToolButtonStyle(Qt::ToolButtonIconOnly);
        button->setAutoRaise(true);
        button->setFocusPolicy(Qt::TabFocus);
        const int size = action == m_play ? PLAY_SIZE : PLAY_SIZE - 6;
        button->setFixedSize(size, size);
        button->setIconSize({20, 20});
        layout->addWidget(button);
    }
    return layout;
}

QLayout *PlayerBar::createTrack()
{
    m_title = new TextLine(this);
    m_title->setObjectName(QStringLiteral("playingTitle"));
    QFont bold = m_title->font();
    bold.setWeight(QFont::DemiBold);
    m_title->setFont(bold);
    m_title->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Preferred);
    m_details = new TextLine(this, Tone::Muted);
    m_details->setObjectName(QStringLiteral("playingDetails"));
    m_position = createTime(this);
    m_duration = createTime(this);
    m_duration->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_seekBar = new JumpSlider(JumpSlider::Handle::Always, this);
    m_seekBar->setObjectName(QStringLiteral("seekBar"));
    m_seekBar->setAccessibleName(tr("Position"));
    m_seekBar->setSingleStep(5000);
    connect(m_seekBar, &JumpSlider::moved, this, [this](int value) { m_player.seek(value / 1000.0); });
    connect(m_seekBar, &QSlider::sliderReleased, this, &PlayerBar::showPosition);

    auto *texts = new QHBoxLayout();
    texts->setSpacing(8);
    texts->addWidget(m_title);
    texts->addWidget(m_details, 1);
    auto *times = new QHBoxLayout();
    times->setSpacing(8);
    times->addWidget(m_position);
    times->addWidget(m_seekBar, 1);
    times->addWidget(m_duration);
    auto *layout = new QVBoxLayout();
    layout->setSpacing(2);
    layout->addLayout(texts);
    layout->addLayout(times);
    return layout;
}

QLayout *PlayerBar::createSound()
{
    m_speaker = new IconLabel(18, this);
    m_volume = new JumpSlider(JumpSlider::Handle::Always, this);
    m_volume->setObjectName(QStringLiteral("volume"));
    m_volume->setAccessibleName(tr("Volume"));
    m_volume->setRange(0, VOLUME_RANGE);
    m_volume->setValue(VOLUME_RANGE);
    m_volume->setSingleStep(2);
    m_volume->setFixedWidth(90);
    connect(m_volume, &JumpSlider::moved, this, [this](int value) {
        m_player.setVolume(static_cast<double>(value) / VOLUME_RANGE);
        refresh();
    });

    auto *menu = new QMenu(this);
    connect(menu, &QMenu::aboutToShow, this, [this, menu] { fillSoundMenu(menu); });
    m_sound = new QPushButton(Icons::icon(QStringLiteral("speaker")), QString(), this);
    m_sound->setObjectName(QStringLiteral("sound"));
    m_sound->setAutoDefault(false);
    m_sound->setMenu(menu);

    auto *layout = new QHBoxLayout();
    layout->setSpacing(8);
    layout->addWidget(m_speaker);
    layout->addWidget(m_volume);
    layout->addWidget(m_sound);
    return layout;
}

void PlayerBar::fillSoundMenu(QMenu *menu)
{
    menu->clear();
    /* Not every system shows the title of a section */
    const auto addHeading = [menu](const QString &text) { menu->addAction(text)->setEnabled(false); };
    addHeading(tr("Audio Device"));
    SoundMenus::addAudioDevices(menu, m_devices);
    menu->addSeparator();
    addHeading(tr("DSD Output"));
    SoundMenus::addDsdOutputs(menu, m_devices);
}

/* === What is shown === */

void PlayerBar::offerStart(bool isOffered)
{
    m_isStartOffered = isOffered;
    refresh();
}

void PlayerBar::toggle()
{
    if (!m_discPlayer.album())
        emit startRequested();
    else if (m_player.state() == Player::State::Playing)
        m_player.pause();
    else
        m_player.play();
}

/** Such as "Evening Light · Stereo · plays at 96 kHz" */
QString PlayerBar::details() const
{
    const Album *album = m_discPlayer.album();
    if (!album)
        return tr("Double-click a track to listen to it.");
    QStringList parts{album->name(), AreaInfo::nameOf(m_discPlayer.channelType())};
    const QString format = m_devices.formatText();
    if (!format.isEmpty())
        parts << tr("plays at %1").arg(format);
    else if (m_player.state() == Player::State::Playing && (album->isDisc() || album->copy))
        parts << tr("waiting for the disc...");
    return parts.join(QStringLiteral(" · "));
}

void PlayerBar::refresh()
{
    const Album *album = m_discPlayer.album();
    const bool isPlaying = m_player.state() == Player::State::Playing;

    m_play->setText(isPlaying ? tr("Pause") : tr("Play"));
    m_play->setIcon(Icons::icon(isPlaying ? QStringLiteral("pause") : QStringLiteral("play")));
    m_play->setEnabled(album || m_isStartOffered);
    m_stop->setEnabled(m_player.state() != Player::State::Stopped);
    m_previous->setEnabled(album);
    m_next->setEnabled(album && m_player.index() + 1 < m_player.items().size());
    for (QAction *action : {m_play, m_previous, m_next}) {
        action->setToolTip(tr("%1 (%2)").arg(action->text(),
                                             action->shortcut().toString(QKeySequence::NativeText)));
    }

    const Album::Track track = album ? album->tracks(m_discPlayer.channelType()).value(m_discPlayer.track())
                                     : Album::Track();
    m_title->setText(album ? album->titleOf(track) : QString());
    m_title->setVisible(album);
    m_details->setText(details());
    m_seekBar->setEnabled(album);
    m_seekBar->setMaximum(qMax(1, qRound(m_player.duration() * 1000.0)));
    m_duration->setText(Formatting::duration(m_player.duration()));
    showPosition();

    const bool isVolumeFixed = m_player.state() != Player::State::Stopped && m_player.format().isDsd();
    m_volume->setEnabled(!isVolumeFixed);
    m_volume->setToolTip(isVolumeFixed ? tr("DSD has no volume here. Use the volume of the DAC.") : tr("Volume"));
    m_speaker->setIcon(isVolumeFixed || m_volume->value() > 0 ? QStringLiteral("volume-2")
                                                              : QStringLiteral("volume-x"));

    const int output = m_devices.dsdOutputIndex();
    const int device = m_devices.audioDeviceIndex();
    const QString sound = output >= 0 ? m_devices.dsdOutputs().at(output)
        : device >= 0 ? m_devices.audioDevices().value(device) : tr("System Default");
    m_sound->setText(m_sound->fontMetrics().elidedText(sound, Qt::ElideRight, SOUND_NAME_WIDTH)
                         .replace(QLatin1Char('&'), QLatin1String("&&")));
    m_sound->setToolTip(tr("Audio device and DSD output: %1").arg(sound).toHtmlEscaped());
}

void PlayerBar::showPosition()
{
    /* It stays under the mouse */
    if (!m_seekBar->isSliderDown())
        m_seekBar->setValue(qRound(m_player.position() * 1000.0));
    m_position->setText(Formatting::duration(m_seekBar->sliderPosition() / 1000.0));
}
