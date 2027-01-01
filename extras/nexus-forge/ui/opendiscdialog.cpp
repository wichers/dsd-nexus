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

#include "opendiscdialog.h"
#include "pipeline/discsource.h"
#include "pipeline/ps3driveworker.h"
#include "textblock.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QThread>
#include <QVBoxLayout>

OpenDiscDialog::OpenDiscDialog(QWidget *parent)
    : QDialog(parent)
    , m_source(new QComboBox(this))
    , m_status(new TextBlock(this, Tone::Muted))
{
    setWindowTitle(tr("Open Disc"));
    auto *intro = new QLabel(tr("A PS3 drive that is connected to this computer, or a player on the "
                                "network."), this);
    intro->setWordWrap(true);

    m_source->setObjectName(QStringLiteral("source"));
    m_source->setEditable(true);
    m_source->setInsertPolicy(QComboBox::NoInsert);
    m_source->setMinimumWidth(320);
    const QStringList recent = DiscSource::recent();
    for (const QString &source : recent) {
        if (DiscSource::isDisc(source))
            m_source->addItem(source);
    }
    m_source->setCurrentIndex(m_source->count() > 0 ? 0 : -1);
    connect(m_source, &QComboBox::editTextChanged, this, &OpenDiscDialog::updateButtons);

    m_status->setObjectName(QStringLiteral("status"));
    m_status->setText(tr("For example %1 or 192.168.1.100:2002. The last ones that worked are in the list.")
                          .arg(DiscSource::exampleDrive()));

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    m_authenticate = buttons->addButton(tr("Authenticate Drive"), QDialogButtonBox::ResetRole);
    m_authenticate->setToolTip(tr("Unlock a PS3 drive, so that it can read an SACD"));
    m_pair = buttons->addButton(tr("Pair Drive..."), QDialogButtonBox::ResetRole);
    m_pair->setToolTip(tr("Only for a drive that refuses to be authenticated"));
    m_open = buttons->addButton(tr("Open"), QDialogButtonBox::AcceptRole);
    m_open->setObjectName(QStringLiteral("openDisc"));
    m_authenticate->setAutoDefault(false);
    m_pair->setAutoDefault(false);
    m_open->setDefault(true);
    connect(m_authenticate, &QPushButton::clicked, this, &OpenDiscDialog::authenticate);
    connect(m_pair, &QPushButton::clicked, this, &OpenDiscDialog::pair);
    connect(buttons, &QDialogButtonBox::accepted, this, &OpenDiscDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &OpenDiscDialog::reject);

    auto *form = new QFormLayout();
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->addRow(tr("Drive or address"), m_source);
    auto *layout = new QVBoxLayout(this);
    layout->setSpacing(12);
    layout->addWidget(intro);
    layout->addLayout(form);
    layout->addWidget(m_status);
    layout->addStretch();
    layout->addWidget(buttons);
    updateButtons();
}

OpenDiscDialog::~OpenDiscDialog()
{
    if (m_thread) {
        m_thread->quit();
        m_thread->wait();
    }
}

QString OpenDiscDialog::source() const
{
    return m_source->currentText().trimmed();
}

void OpenDiscDialog::accept()
{
    if (!DiscSource::isDisc(source())) {
        m_status->setTone(Tone::Bad);
        m_status->setText(tr("\"%1\" is not a drive or a network address with a port.").arg(source()));
        return;
    }
    QDialog::accept();
}

void OpenDiscDialog::reject()
{
    if (!m_thread)
        QDialog::reject();
}

void OpenDiscDialog::updateButtons()
{
    const bool isReady = !m_thread && !source().isEmpty();
    m_source->setEnabled(!m_thread);
    for (QPushButton *button : {m_authenticate, m_pair, m_open})
        button->setEnabled(isReady);
}

/* === Preparing a drive === */

void OpenDiscDialog::authenticate()
{
    useDrive("authenticate", tr("Authenticating..."));
}

void OpenDiscDialog::pair()
{
    const auto reply = QMessageBox::warning(this, tr("Pair Drive"),
        tr("You are about to pair the drive at \"%1\".\n\n"
           "This operation writes cryptographic data to the drive. "
           "Only proceed if you know what you are doing.\n\n"
           "Continue?").arg(source()),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (reply == QMessageBox::Yes)
        useDrive("pair", tr("Pairing drive..."));
}

void OpenDiscDialog::useDrive(const char *slot, const QString &status)
{
    emit sourceNeeded(source());
    m_status->setTone(Tone::Muted);
    m_status->setText(status);
    m_thread = new QThread(this);
    auto *worker = new Ps3DriveWorker;
    worker->moveToThread(m_thread);
    connect(m_thread, &QThread::finished, worker, &QObject::deleteLater);
    connect(worker, &Ps3DriveWorker::finished, this, &OpenDiscDialog::endDriveUse);
    m_thread->start();
    QMetaObject::invokeMethod(worker, slot, Qt::QueuedConnection, Q_ARG(QString, source()));
    updateButtons();
}

void OpenDiscDialog::endDriveUse(int result, const QString &message)
{
    m_thread->quit();
    m_thread->wait();
    delete m_thread;
    m_thread = nullptr;
    m_status->setTone(result == 0 ? Tone::Good : Tone::Bad);
    m_status->setText(result == 0 ? message : tr("Failed: %1").arg(message));
    updateButtons();
}
