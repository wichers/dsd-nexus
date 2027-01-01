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

#include "convertstrip.h"
#include "icons.h"
#include "primarybutton.h"
#include "slimbar.h"
#include "textline.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QVBoxLayout>

namespace {

void setUp(QFrame *strip)
{
    strip->setAutoFillBackground(true);
    strip->setBackgroundRole(QPalette::Window);
}

} // namespace

/* === ConvertStrip === */

ConvertStrip::ConvertStrip(QWidget *parent)
    : QFrame(parent)
    , m_formats(new TextLine(this))
    , m_detail(new TextLine(this, Tone::Muted))
    , m_copy(new QPushButton(Icons::icon(QStringLiteral("download")), tr("Copy to ISO..."), this))
    , m_add(new QPushButton(tr("Add to Queue"), this))
    , m_convert(new PrimaryButton(tr("Convert"), this))
{
    setUp(this);
    m_formats->setObjectName(QStringLiteral("formats"));
    m_detail->setObjectName(QStringLiteral("detail"));
    m_copy->setObjectName(QStringLiteral("copyDisc"));
    m_add->setObjectName(QStringLiteral("addToQueue"));
    m_convert->setObjectName(QStringLiteral("convert"));
    QFont bold = m_formats->font();
    bold.setWeight(QFont::DemiBold);
    m_formats->setFont(bold);
    m_formats->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Preferred);

    auto *change = new QLabel(QStringLiteral("<a href=\"settings\">%1</a>").arg(tr("Change...")), this);
    change->setObjectName(QStringLiteral("change"));
    change->setToolTip(tr("Formats, names and folder of the output"));
    change->setTextInteractionFlags(Qt::LinksAccessibleByMouse | Qt::LinksAccessibleByKeyboard);
    connect(change, &QLabel::linkActivated, this, &ConvertStrip::settingsRequested);
    connect(m_copy, &QPushButton::clicked, this, &ConvertStrip::copyRequested);
    connect(m_add, &QPushButton::clicked, this, &ConvertStrip::addRequested);
    connect(m_convert, &QPushButton::clicked, this, &ConvertStrip::convertRequested);
    m_add->setToolTip(tr("Convert it later, with the other tasks in the queue"));

    auto *formats = new QHBoxLayout();
    formats->setSpacing(10);
    formats->addWidget(m_formats);
    formats->addWidget(change);
    formats->addStretch();
    auto *texts = new QVBoxLayout();
    texts->setSpacing(1);
    texts->addLayout(formats);
    texts->addWidget(m_detail);
    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(20, 10, 20, 10);
    layout->setSpacing(8);
    layout->addLayout(texts, 1);
    layout->addSpacing(10);
    layout->addWidget(m_copy);
    layout->addWidget(m_add);
    layout->addWidget(m_convert);
}

void ConvertStrip::setFormats(const QString &formats)
{
    m_formats->setText(formats);
}

void ConvertStrip::setDetail(const QString &detail, bool isReady)
{
    m_detail->setText(detail);
    m_detail->setTone(isReady ? Tone::Muted : Tone::Warning);
    m_add->setEnabled(isReady);
    m_convert->setEnabled(isReady);
}

void ConvertStrip::setAlbumCount(int count)
{
    m_convert->setText(count > 1 ? tr("Convert %1 Albums").arg(count) : tr("Convert"));
}

void ConvertStrip::setCopyOffered(bool isOffered)
{
    m_copy->setVisible(isOffered);
}

/* === CopyStrip === */

CopyStrip::CopyStrip(QWidget *parent)
    : QFrame(parent)
    , m_path(new TextLine(this))
    , m_bar(new SlimBar(this))
    , m_detail(new TextLine(this, Tone::Muted))
    , m_cancel(new QPushButton(tr("Cancel Copy"), this))
{
    setUp(this);
    m_detail->setObjectName(QStringLiteral("copyDetail"));
    m_cancel->setObjectName(QStringLiteral("cancelCopy"));
    connect(m_cancel, &QPushButton::clicked, this, &CopyStrip::cancelRequested);

    auto *texts = new QVBoxLayout();
    texts->setSpacing(4);
    texts->addWidget(m_path);
    texts->addWidget(m_bar);
    texts->addWidget(m_detail);
    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(20, 10, 20, 10);
    layout->setSpacing(16);
    layout->addLayout(texts, 1);
    layout->addWidget(m_cancel);
}

void CopyStrip::setProgress(const QString &path, double percent, const QString &detail, bool canCancel)
{
    m_path->setText(path);
    m_bar->setValue(qRound(percent));
    m_detail->setText(detail);
    m_cancel->setEnabled(canCancel);
}
