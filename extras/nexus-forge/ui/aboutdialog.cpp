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

#include "aboutdialog.h"
#include "bigtext.h"

#include <nexus-forge/version.h>

#include <QDialogButtonBox>
#include <QFile>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTabWidget>
#include <QVBoxLayout>

namespace {

constexpr int ICON_SIZE = 64;

QString contentsOf(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        qWarning("\"%s\" is missing", qUtf8Printable(path));
        return QString();
    }
    return QString::fromUtf8(file.readAll());
}

} // namespace

AboutDialog::AboutDialog(QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(tr("About Nexus Forge"));

    auto *icon = new QLabel(this);
    icon->setPixmap(windowIcon().pixmap(QSize(ICON_SIZE, ICON_SIZE), devicePixelRatio()));
    auto *name = new QLabel(tr("Nexus Forge %1").arg(QStringLiteral(NEXUS_FORGE_VERSION_STRING)), this);
    name->setFont(bigText(name->font(), 1.5));
    name->setTextInteractionFlags(Qt::TextSelectableByMouse);
    auto *text = new QLabel(
        tr("Plays SACD images, DSF and DSDIFF files, converts them to DSF, DSDIFF, WAV and FLAC, and copies "
           "SACDs to ISO files. Part of <a href=\"%1\">DSD Nexus</a>.")
            .arg(QStringLiteral("https://github.com/wichers/dsd-nexus")), this);
    text->setWordWrap(true);
    text->setOpenExternalLinks(true);

    const auto addLicence = [this](QTabWidget *tabs, const QString &title, const QString &path) {
        auto *view = new QPlainTextEdit(contentsOf(path), this);
        view->setReadOnly(true);
        tabs->addTab(view, title);
    };
    auto *licences = new QTabWidget(this);
    addLicence(licences, tr("Nexus Forge"), QStringLiteral(":/licences/nexus-forge.txt"));
    addLicence(licences, tr("QtAVPlayer"), QStringLiteral(":/licences/qtavplayer.txt"));
    addLicence(licences, tr("Lucide icons"), QStringLiteral(":/licences/lucide.txt"));

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    QPushButton *aboutQt = buttons->addButton(tr("About Qt"), QDialogButtonBox::HelpRole);
    aboutQt->setAutoDefault(false);
    connect(aboutQt, &QPushButton::clicked, this, [this] { QMessageBox::aboutQt(this); });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto *texts = new QVBoxLayout();
    texts->addWidget(name);
    texts->addWidget(text);
    auto *head = new QHBoxLayout();
    head->setSpacing(18);
    head->addWidget(icon, 0, Qt::AlignTop);
    head->addLayout(texts, 1);
    auto *layout = new QVBoxLayout(this);
    layout->setSpacing(14);
    layout->addLayout(head);
    layout->addWidget(licences, 1);
    layout->addWidget(buttons);
    resize(600, 460);
}
