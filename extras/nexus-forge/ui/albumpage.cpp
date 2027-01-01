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

#include "albumpage.h"
#include "albumcover.h"
#include "bigtext.h"
#include "iconlabel.h"
#include "icons.h"
#include "pipeline/discsource.h"
#include "services/formatting.h"
#include "textline.h"
#include "tracktable.h"

#include <QButtonGroup>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QRadioButton>
#include <QStackedWidget>
#include <QVBoxLayout>

namespace {

constexpr int COVER_SIZE = 156;
constexpr int FACTS_PER_ROW = 2;

/** A text that can be copied, for example to search for the album */
QLabel *createValue(const QString &text, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    label->setTextFormat(Qt::PlainText);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    label->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    label->setToolTip(text.toHtmlEscaped());
    return label;
}

} // namespace

AlbumPage::AlbumPage(QWidget *parent)
    : QWidget(parent)
    , m_pages(new QStackedWidget(this))
    , m_areaButtons(new QButtonGroup(this))
{
    m_content = createContent();
    m_message = createMessage();
    m_pages->addWidget(m_content);
    m_pages->addWidget(m_message);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(m_pages);
}

QWidget *AlbumPage::createContent()
{
    auto *content = new QWidget(this);
    m_cover = new AlbumCover(content);
    m_cover->setFixedSize(COVER_SIZE, COVER_SIZE);

    m_title = new QLabel(content);
    m_title->setObjectName(QStringLiteral("title"));
    m_title->setFont(bigText(m_title->font(), 1.75));
    m_title->setTextFormat(Qt::PlainText);
    m_title->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_title->setWordWrap(true);
    m_artist = new TextLine(content);
    QFont artist = m_artist->font();
    artist.setPointSizeF(artist.pointSizeF() * 1.15);
    m_artist->setFont(artist);

    m_facts = new QGridLayout();
    m_facts->setHorizontalSpacing(12);
    m_facts->setVerticalSpacing(1);
    for (int i = 0; i < FACTS_PER_ROW; ++i)
        m_facts->setColumnStretch(2 * i + 1, 1);

    m_areas = new QWidget(content);
    m_areas->setAccessibleName(tr("Area"));
    m_areaLayout = new QHBoxLayout(m_areas);
    m_areaLayout->setContentsMargins(0, 0, 0, 0);
    m_areaLayout->setSpacing(20);

    auto *texts = new QVBoxLayout();
    texts->setSpacing(2);
    texts->addWidget(m_title);
    texts->addWidget(m_artist);
    texts->addSpacing(6);
    texts->addLayout(m_facts);
    texts->addStretch(1);
    texts->addSpacing(8);
    texts->addWidget(m_areas);

    auto *head = new QHBoxLayout();
    head->setContentsMargins(20, 18, 20, 14);
    head->setSpacing(20);
    head->addWidget(m_cover, 0, Qt::AlignTop);
    head->addLayout(texts, 1);

    m_tracks = new TrackTable(content);
    auto *layout = new QVBoxLayout(content);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addLayout(head);
    layout->addWidget(m_tracks, 1);
    return content;
}

QWidget *AlbumPage::createMessage()
{
    auto *page = new QWidget(this);
    m_messageIcon = new IconLabel(56, page);
    m_messageTitle = new QLabel(page);
    m_messageTitle->setFont(bigText(m_messageTitle->font(), 1.4));
    m_messageText = new QLabel(page);
    m_messageText->setObjectName(QStringLiteral("message"));
    for (QLabel *label : {m_messageTitle, m_messageText}) {
        label->setTextFormat(Qt::PlainText);
        label->setAlignment(Qt::AlignCenter);
        label->setWordWrap(true);
    }
    m_messageText->setForegroundRole(QPalette::PlaceholderText);
    m_messageText->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_readAgain = new QPushButton(Icons::icon(QStringLiteral("rotate-ccw")), tr("Try Again"), page);
    m_readAgain->setObjectName(QStringLiteral("readAgain"));
    m_close = new QPushButton(tr("Close"), page);
    connect(m_readAgain, &QPushButton::clicked, this, &AlbumPage::readAgainRequested);
    connect(m_close, &QPushButton::clicked, this, &AlbumPage::closeRequested);

    auto *buttons = new QHBoxLayout();
    buttons->addStretch();
    buttons->addWidget(m_readAgain);
    buttons->addWidget(m_close);
    buttons->addStretch();
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(40, 20, 40, 20);
    layout->setSpacing(12);
    layout->addStretch();
    layout->addWidget(m_messageIcon, 0, Qt::AlignHCenter);
    layout->addWidget(m_messageTitle);
    layout->addWidget(m_messageText);
    layout->addLayout(buttons);
    layout->addStretch();
    return page;
}

void AlbumPage::showAlbum(const Album &album)
{
    if (album.state != Album::Ready) {
        showMessage(album);
        m_pages->setCurrentWidget(m_message);
        return;
    }
    m_cover->setAlbum(album);
    m_title->setText(album.name());
    m_artist->setText(album.disc().artist);
    m_artist->setVisible(!album.disc().artist.isEmpty());
    showFacts(album);
    showAreas(album);
    m_tracks->setAlbum(album);
    m_pages->setCurrentWidget(m_content);
}

void AlbumPage::showMessage(const Album &album)
{
    const QString name = DiscSource::name(album.path());
    const bool isUnreadable = album.state == Album::Unreadable;
    m_messageIcon->setIcon(isUnreadable ? QStringLiteral("triangle-exclamation-point")
                                        : QStringLiteral("disc-3"), Tone::Muted);
    m_messageTitle->setText(isUnreadable ? tr("%1 cannot be read").arg(name) : tr("Reading %1...").arg(name));
    m_messageText->setText(isUnreadable
                               ? tr("%1 It is left out when you convert.").arg(album.error)
                               : album.isDisc() ? tr("A player on the network can take a while to answer.")
                                                : QString());
    m_messageText->setVisible(!m_messageText->text().isEmpty());
    m_readAgain->setVisible(isUnreadable);
}

void AlbumPage::showFacts(const Album &album)
{
    const DiscInfo &disc = album.disc();
    QList<std::pair<QString, QString>> facts{
        {tr("Label"), disc.label},
        {tr("Released"), disc.released},
        {tr("Catalogue"), disc.catalogNumber},
        {tr("Genre"), disc.genre},
        {tr("Disc"), disc.discTotal > 1 ? tr("%1 of %2").arg(disc.discNumber).arg(disc.discTotal) : QString()},
        {tr("Source"), album.sourceText()},
        {tr("From"), album.isDisc() ? album.path() : QString()},
        {tr("Copyright"), disc.copyright},
    };
    facts.removeIf([](const auto &fact) { return fact.second.isEmpty(); });

    QStringList texts;
    for (const auto &[name, value] : std::as_const(facts))
        texts << name << value;
    const QString shown = texts.join(QLatin1Char('\n'));
    if (shown == m_shownFacts)
        return;
    m_shownFacts = shown;

    while (QLayoutItem *item = m_facts->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    for (int i = 0; i < facts.size(); ++i) {
        const int row = i / FACTS_PER_ROW;
        const int column = 2 * (i % FACTS_PER_ROW);
        auto *name = new QLabel(facts.at(i).first, m_content);
        name->setForegroundRole(QPalette::PlaceholderText);
        m_facts->addWidget(name, row, column);
        m_facts->addWidget(createValue(facts.at(i).second, m_content), row, column + 1);
    }
}

void AlbumPage::showAreas(const Album &album)
{
    const QList<int> types = album.areas();
    QList<std::pair<QString, QString>> choices;     /* Text and tip */
    for (const int type : types) {
        const AreaInfo area = album.area(type);
        const bool isStereo = area.channels == 2;
        choices << std::pair(isStereo ? area.name() : tr("%1 (%2)").arg(area.name(), area.speakers),
                             area.summary());
    }
    if (types.size() > 1)
        choices << std::pair(tr("Both"), tr("Each is converted to a folder of its own"));

    /* The buttons stay as long as they fit, so that they keep the focus */
    const QList<QAbstractButton *> buttons = m_areaButtons->buttons();
    bool isSame = types.size() > 1 && buttons.size() == choices.size();
    for (int i = 0; isSame && i < choices.size(); ++i)
        isSame = buttons.at(i)->text() == choices.at(i).first && buttons.at(i)->toolTip() == choices.at(i).second;
    if (!isSame) {
        for (QAbstractButton *button : buttons)
            m_areaButtons->removeButton(button);
        while (QLayoutItem *item = m_areaLayout->takeAt(0)) {
            if (QWidget *widget = item->widget()) {
                widget->hide();
                widget->deleteLater();      /* It can be the button that was clicked */
            }
            delete item;
        }
        if (types.size() == 1) {
            auto *label = new QLabel(choices.first().second, m_areas);
            label->setForegroundRole(QPalette::PlaceholderText);
            m_areaLayout->addWidget(label);
        } else {
            for (int i = 0; i < choices.size(); ++i) {
                auto *button = new QRadioButton(choices.at(i).first, m_areas);
                button->setToolTip(choices.at(i).second);
                const QList<int> chosen = i < types.size() ? QList<int>{types.at(i)} : types;
                connect(button, &QRadioButton::clicked, this, [this, chosen] { emit areasChosen(chosen); });
                m_areaButtons->addButton(button, i);
                m_areaLayout->addWidget(button);
            }
        }
        m_areaLayout->addStretch();
    }
    if (types.size() > 1) {
        const qsizetype index = album.channelTypes.size() > 1 ? types.size()
                                                              : types.indexOf(album.channelTypes.first());
        m_areaButtons->button(static_cast<int>(index))->setChecked(true);
    }
}
