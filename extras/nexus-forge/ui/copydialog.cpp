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

#include "copydialog.h"
#include "pipeline/disccopier.h"
#include "services/formatting.h"
#include "textline.h"

#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QStorageInfo>
#include <QVBoxLayout>

CopyDialog::CopyDialog(const DiscInfo &disc, QWidget *parent)
    : QDialog(parent)
    , m_size(disc.size)
    , m_path(new QLineEdit(QDir::toNativeSeparators(DiscCopier::suggestedPath(disc)), this))
    , m_space(new TextLine(this, Tone::Muted))
{
    setWindowTitle(tr("Copy to ISO File"));
    m_path->setObjectName(QStringLiteral("path"));
    m_path->setMinimumWidth(360);
    m_space->setObjectName(QStringLiteral("space"));
    auto *browse = new QPushButton(tr("Browse..."), this);
    connect(browse, &QPushButton::clicked, this, &CopyDialog::browse);
    connect(m_path, &QLineEdit::textChanged, this, &CopyDialog::showSpace);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    m_copy = buttons->addButton(tr("Copy"), QDialogButtonBox::AcceptRole);
    m_copy->setDefault(true);
    connect(buttons, &QDialogButtonBox::accepted, this, &CopyDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &CopyDialog::reject);

    auto *file = new QHBoxLayout();
    file->addWidget(m_path, 1);
    file->addWidget(browse);
    auto *form = new QFormLayout();
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->addRow(tr("File"), file);
    form->addRow(QString(), m_space);
    auto *hint = new QLabel(tr("You can listen and convert while it copies."), this);
    hint->setForegroundRole(QPalette::PlaceholderText);
    form->addRow(QString(), hint);
    auto *layout = new QVBoxLayout(this);
    layout->setSpacing(14);
    layout->addLayout(form);
    layout->addStretch();
    layout->addWidget(buttons);
    showSpace();
}

QString CopyDialog::path() const
{
    const QFileInfo file(QDir::fromNativeSeparators(m_path->text().trimmed()));
    if (file.fileName().isEmpty())
        return QString();
    /* The type of a file is known by its extension when it is opened */
    const bool isIso = file.suffix().compare(QLatin1String("iso"), Qt::CaseInsensitive) == 0;
    return file.absoluteFilePath() + (isIso ? QString() : QStringLiteral(".iso"));
}

void CopyDialog::browse()
{
    const QString chosen = QFileDialog::getSaveFileName(this, tr("Copy to ISO File"), path(),
                                                        tr("ISO images (*.iso);;All files (*)"));
    if (chosen.isEmpty())
        return;
    m_path->setText(QDir::toNativeSeparators(chosen));
    m_replaceable = QFileInfo(chosen).absoluteFilePath();   /* The file dialog has asked */
}

void CopyDialog::showSpace()
{
    m_copy->setEnabled(!path().isEmpty());
    const QString needed = tr("Needs %1").arg(Formatting::size(m_size));
    const QStorageInfo storage(QFileInfo(path()).absolutePath());
    if (path().isEmpty() || !storage.isValid()) {
        m_space->setText(needed + QLatin1Char('.'));
        m_space->setTone(Tone::Muted);
        return;
    }
    /* A file that is replaced stays until the copy is complete */
    const auto available = static_cast<quint64>(qMax<qint64>(0, storage.bytesAvailable()));
    m_space->setText(tr("%1; %2 is free.").arg(needed, Formatting::size(available)));
    m_space->setTone(available < m_size ? Tone::Bad : Tone::Muted);
}

void CopyDialog::accept()
{
    const QString file = path();
    if (file != m_replaceable && QFileInfo::exists(file)) {
        const auto reply = QMessageBox::question(this, windowTitle(),
                                                 tr("\"%1\" already exists. Replace it?")
                                                     .arg(QFileInfo(file).fileName()),
                                                 QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (reply != QMessageBox::Yes)
            return;
    }
    QDialog::accept();
}
