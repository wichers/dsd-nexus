/*
 * DSD Nexus - Qt6 frontend for DSD audio conversion
 * Copyright (c) 2026 Alexander Wichers
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "extractdialog.h"
#include "discinfowidget.h"
#include "services/constants.h"
#include "services/formatting.h"
#ifndef SACD_NO_PS3DRIVE
#include "pipeline/ps3driveworker.h"
#endif

#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QSettings>
#include <QStandardPaths>
#include <QThread>
#include <QUrl>
#include <QVBoxLayout>

ExtractDialog::ExtractDialog(QWidget *parent)
    : QDialog(parent)
#ifndef SACD_NO_PS3DRIVE
    , m_driveWorker(nullptr)
#endif
    , m_state(Idle)
    , m_thread(nullptr)
    , m_worker(nullptr)
    , m_copyAfterReading(false)
    , m_copyIsQueued(false)
{
    setWindowTitle(tr("Extract SACD"));

    auto *layout = new QVBoxLayout(this);
    layout->addWidget(createSource());

    m_grpDisc = new QGroupBox(tr("Disc"), this);
    m_disc = new DiscInfoWidget(true, m_grpDisc);
    (new QVBoxLayout(m_grpDisc))->addWidget(m_disc);
    m_grpDisc->hide();
    layout->addWidget(m_grpDisc);

    layout->addWidget(createOutput());

    m_progressBar = new QProgressBar(this);
    m_progressBar->setValue(0);
    m_lblStatus = new QLabel(this);
    m_lblStatus->setTextFormat(Qt::PlainText);
    m_lblStatus->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_lblStatus->setWordWrap(true);
    layout->addWidget(m_progressBar);
    layout->addWidget(m_lblStatus);
    layout->addStretch();
    layout->addLayout(createButtons());

    m_cboSource->setObjectName("source");
    m_btnConnect->setObjectName("connect");
    m_editOutput->setObjectName("output");
    m_btnStart->setObjectName("start");
    m_btnCancel->setObjectName("cancel");
    m_btnAddToQueue->setObjectName("addToQueue");
    m_lblStatus->setObjectName("status");

    connect(m_cboSource, &QComboBox::editTextChanged, this, &ExtractDialog::sourceChanged);
    connect(m_editOutput, &QLineEdit::textChanged, this, &ExtractDialog::updateButtons);

    resize(620, sizeHint().height());
    setState(Idle);
}

ExtractDialog::~ExtractDialog()
{
    if (m_worker)
        m_worker->cancel();
    endWorkerThread();
}

QWidget *ExtractDialog::createSource()
{
    auto *group = new QGroupBox(tr("Source"), this);
    m_cboSource = new QComboBox(group);
    m_cboSource->setEditable(true);
    m_cboSource->setInsertPolicy(QComboBox::NoInsert);
    m_cboSource->addItems(QSettings().value("extract/recent_sources").toStringList());
    m_cboSource->setCurrentIndex(m_cboSource->count() > 0 ? 0 : -1);
#ifdef Q_OS_WIN
    m_cboSource->lineEdit()->setPlaceholderText(tr("D:, 192.168.1.100:2002 or disc.iso"));
#else
    m_cboSource->lineEdit()->setPlaceholderText(tr("/dev/sr0, 192.168.1.100:2002 or disc.iso"));
#endif
    m_cboSource->setToolTip(tr("A drive, the network address of a player, or a disc image"));
    m_btnBrowseSource = new QPushButton(tr("Browse..."), group);
    m_btnConnect = new QPushButton(tr("Connect"), group);
    m_btnConnect->setToolTip(tr("Show what is on the disc, without copying it"));
    connect(m_btnBrowseSource, &QPushButton::clicked, this, &ExtractDialog::browseSource);
    connect(m_btnConnect, &QPushButton::clicked, this, &ExtractDialog::readDisc);

    auto *layout = new QVBoxLayout(group);
    auto *row = new QHBoxLayout();
    row->addWidget(m_cboSource, 1);
    row->addWidget(m_btnBrowseSource);
    row->addWidget(m_btnConnect);
    layout->addLayout(row);

#ifndef SACD_NO_PS3DRIVE
    m_btnAuthenticate = new QPushButton(tr("Authenticate Drive"), group);
    m_btnPair = new QPushButton(tr("Pair Drive"), group);
    connect(m_btnAuthenticate, &QPushButton::clicked, this, &ExtractDialog::authenticateDrive);
    connect(m_btnPair, &QPushButton::clicked, this, &ExtractDialog::pairDrive);
    auto *driveRow = new QHBoxLayout();
    driveRow->addWidget(m_btnAuthenticate);
    driveRow->addWidget(m_btnPair);
    driveRow->addStretch();
    layout->addLayout(driveRow);
#endif
    return group;
}

QWidget *ExtractDialog::createOutput()
{
    auto *group = new QGroupBox(tr("ISO File"), this);
    m_editOutput = new QLineEdit(group);
    m_editOutput->setPlaceholderText(tr("Named after the album"));
    m_btnBrowseOutput = new QPushButton(tr("Browse..."), group);
    connect(m_btnBrowseOutput, &QPushButton::clicked, this, &ExtractDialog::browseOutput);

    auto *layout = new QHBoxLayout(group);
    layout->addWidget(m_editOutput, 1);
    layout->addWidget(m_btnBrowseOutput);
    return group;
}

QLayout *ExtractDialog::createButtons()
{
    m_btnOpenFolder = new QPushButton(tr("Open Folder"), this);
    m_btnAddToQueue = new QPushButton(tr("Add to Queue..."), this);
    m_btnStart = new QPushButton(tr("Start"), this);
    m_btnStart->setDefault(true);
    m_btnCancel = new QPushButton(tr("Cancel"), this);
    auto *close = new QPushButton(tr("Close"), this);

    connect(m_btnOpenFolder, &QPushButton::clicked, this, [this]() {
        QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(m_copiedFile).absolutePath()));
    });
    connect(m_btnAddToQueue, &QPushButton::clicked, this, &ExtractDialog::addToQueue);
    connect(m_btnStart, &QPushButton::clicked, this, &ExtractDialog::startCopy);
    connect(m_btnCancel, &QPushButton::clicked, this, &ExtractDialog::cancel);
    connect(close, &QPushButton::clicked, this, &ExtractDialog::reject);

    /* Enter in a text field starts the copy */
    const QList<QPushButton *> buttons = findChildren<QPushButton *>();
    for (QPushButton *button : buttons)
        button->setAutoDefault(button == m_btnStart);

    auto *layout = new QHBoxLayout();
    layout->addWidget(m_btnOpenFolder);
    layout->addWidget(m_btnAddToQueue);
    layout->addStretch();
    layout->addWidget(m_btnStart);
    layout->addWidget(m_btnCancel);
    layout->addWidget(close);
    return layout;
}

/* === Input === */

QString ExtractDialog::source() const
{
    return m_cboSource->currentText().trimmed();
}

QString ExtractDialog::output() const
{
    return QDir::fromNativeSeparators(m_editOutput->text().trimmed());
}

/** The disc on screen and its file name no longer belong to the source */
void ExtractDialog::sourceChanged()
{
    m_grpDisc->hide();
    if (output() == m_suggestedOutput)
        m_editOutput->clear();
    updateButtons();
}

void ExtractDialog::browseSource()
{
    const QString path = QFileDialog::getOpenFileName(
        this, tr("Select Disc Image"), QFileInfo(source()).absolutePath(),
        tr("ISO Images (*.iso);;All Files (*)"));
    if (!path.isEmpty())
        m_cboSource->setEditText(QDir::toNativeSeparators(path));
}

void ExtractDialog::browseOutput()
{
    const QString path = QFileDialog::getSaveFileName(
        this, tr("Save SACD ISO Image"),
        output().isEmpty() ? QSettings().value("extract/last_output_dir").toString() : output(),
        tr("ISO Images (*.iso);;All Files (*)"));
    if (path.isEmpty())
        return;
    m_editOutput->setText(QDir::toNativeSeparators(path));
    m_overwriteConfirmed = path; /* the file dialog asked */
}

bool ExtractDialog::mayOverwrite(const QString &path)
{
    if (path == m_overwriteConfirmed || !QFileInfo::exists(path))
        return true;
    const auto reply = QMessageBox::question(
        this, windowTitle(),
        tr("\"%1\" already exists. Replace it?").arg(QFileInfo(path).fileName()),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    return reply == QMessageBox::Yes;
}

/** Put a source that works at the top of the list */
void ExtractDialog::rememberSource()
{
    const QString current = source();
    QSettings settings;
    QStringList recent = settings.value("extract/recent_sources").toStringList();
    recent.removeAll(current);
    recent.prepend(current);
    recent = recent.mid(0, Constants::getInteger("NumRecentPaths"));
    settings.setValue("extract/recent_sources", recent);

    const QSignalBlocker blocker(m_cboSource); /* the source stays the same */
    m_cboSource->clear();
    m_cboSource->addItems(recent);
    m_cboSource->setCurrentIndex(0);
}

/* === Reading and copying === */

void ExtractDialog::readDisc()
{
    if (m_state != Idle || source().isEmpty())
        return;
    startWorker(Reading);
    m_progressBar->setValue(0);
    m_lblStatus->setText(tr("Connecting..."));
    QMetaObject::invokeMethod(m_worker, "readDisc", Qt::QueuedConnection,
                              Q_ARG(QString, source()));
}

void ExtractDialog::startCopy()
{
    if (m_state != Idle || source().isEmpty())
        return;
    if (output().isEmpty()) {
        m_copyAfterReading = true;
        readDisc();
        return;
    }

    const QString path = output();
    if (!mayOverwrite(path))
        return;
    m_overwriteConfirmed.clear(); /* for this copy only */
    QSettings().setValue("extract/last_output_dir", QFileInfo(path).absolutePath());

    startWorker(Copying);
    m_copiedFile = path;
    m_copySummary.clear();
    m_copyIsQueued = false;
    m_rate.reset();
    m_progressBar->setValue(0);
    m_lblStatus->setText(tr("Connecting..."));
    QMetaObject::invokeMethod(m_worker, "run", Qt::QueuedConnection,
                              Q_ARG(QString, source()), Q_ARG(QString, path));
}

void ExtractDialog::cancel()
{
    m_copyAfterReading = false;
    if (!m_worker)
        return;
    m_worker->cancel();
    m_copy.reset();
    updateButtons();
    m_lblStatus->setText(tr("Cancelling..."));
    m_btnCancel->setEnabled(false);
}

void ExtractDialog::addToQueue()
{
    if (m_copy) {
        m_copyIsQueued = true;
        emit addCopyToQueueRequested(m_copiedFile, m_discInfo, m_copy);
    } else {
        emit addToQueueRequested(m_copiedFile);
    }
}

void ExtractDialog::showDisc(const DiscInfo &disc)
{
    m_discInfo = disc;
    m_disc->setInfo(disc);
    m_grpDisc->show();

    if (!output().isEmpty())
        return;
    const QString directory = QSettings().value(
        "extract/last_output_dir",
        QStandardPaths::writableLocation(QStandardPaths::MusicLocation)).toString();
    m_suggestedOutput = QDir(directory).filePath(disc.fileName + QStringLiteral(".iso"));
    m_editOutput->setText(QDir::toNativeSeparators(m_suggestedOutput));
}

void ExtractDialog::showProgress(quint64 bytesDone, quint64 bytesTotal, qint64 elapsedMs)
{
    const double done = static_cast<double>(bytesDone);
    const double seconds = static_cast<double>(elapsedMs) / 1000.0;
    const double average = seconds > 0.0 ? done / seconds : 0.0;
    m_rate.add(elapsedMs, done);
    m_progressBar->setValue(static_cast<int>(done / static_cast<double>(bytesTotal) * 100.0));

    if (bytesDone == bytesTotal) {
        m_copySummary = tr("Copied %1 in %2, average %3.")
                            .arg(Formatting::size(bytesTotal), Formatting::duration(seconds),
                                 Formatting::transferRate(average));
        return;
    }
    if (!m_btnCancel->isEnabled())
        return; /* keep the message that it is being cancelled */

    QStringList parts{tr("Copied %1 of %2").arg(Formatting::size(bytesDone),
                                                Formatting::size(bytesTotal))};
    const double rate = m_rate.perSecond();
    if (rate > 0.0) {
        parts << tr("Speed: %1 (average %2)").arg(Formatting::transferRate(rate),
                                                  Formatting::transferRate(average))
              << tr("Elapsed: %1").arg(Formatting::duration(seconds))
              << tr("Left: %1").arg(Formatting::duration(
                     static_cast<double>(bytesTotal - bytesDone) / rate));
    }
    m_lblStatus->setText(parts.join(QStringLiteral("   \u00b7   ")));
}

void ExtractDialog::operationFinished(ExtractWorker::Result result, const QString &errorMessage)
{
    const bool copied = (m_state == Copying);
    const bool copyNext = m_copyAfterReading && result == ExtractWorker::Succeeded;
    m_copyAfterReading = false;
    m_copy.reset();
    endWorkerThread();

    if (result != ExtractWorker::Succeeded) {
        m_progressBar->setValue(0);
        if (copied)
            m_copiedFile.clear();
    }
    setState(Idle);

    switch (result) {
    case ExtractWorker::Succeeded:
        rememberSource();
        m_lblStatus->setText(copied ? m_copySummary : QString());
        break;
    case ExtractWorker::Cancelled:
        m_lblStatus->setText(tr("Cancelled."));
        break;
    case ExtractWorker::Failed:
        m_lblStatus->setText(errorMessage);
        break;
    }

    if (copied && result != ExtractWorker::Cancelled)
        emit copyFinished(result == ExtractWorker::Succeeded);
    if (copyNext)
        startCopy();
}

void ExtractDialog::reject()
{
    if (m_state == UsingDrive) {
        m_lblStatus->setText(tr("Please wait until the drive operation has finished."));
        return;
    }
    if (m_state == Copying && m_btnCancel->isEnabled()) {
        QString question = tr("The disc is still being copied. Cancel the copy?");
        if (m_copyIsQueued)
            question += QLatin1Char('\n') + tr("Conversions that still need the disc will fail.");
        const auto reply = QMessageBox::question(
            this, windowTitle(), question,
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (reply != QMessageBox::Yes)
            return;
    }
    /* The copy can have ended while the question was open. If not, it ends in
     * the background, because a player that does not answer takes a while. */
    cancel();
    QDialog::reject();
}

/* === State and threads === */

void ExtractDialog::setState(State state)
{
    m_state = state;
    updateButtons();
}

void ExtractDialog::updateButtons()
{
    const bool idle = (m_state == Idle);
    const bool hasSource = !source().isEmpty();
    m_cboSource->setEnabled(idle);
    m_btnBrowseSource->setEnabled(idle);
    m_btnConnect->setEnabled(idle && hasSource);
    m_editOutput->setEnabled(idle);
    m_btnBrowseOutput->setEnabled(idle);
    m_btnStart->setEnabled(idle && hasSource);
    m_btnCancel->setEnabled(m_state == Reading || m_state == Copying);
    m_btnOpenFolder->setVisible(idle && !m_copiedFile.isEmpty());
    m_btnAddToQueue->setVisible((idle && !m_copiedFile.isEmpty())
                                || (m_copy && m_discInfo.isValid()));
#ifndef SACD_NO_PS3DRIVE
    m_btnAuthenticate->setEnabled(idle && hasSource);
    m_btnPair->setEnabled(idle && hasSource);
#endif
}

void ExtractDialog::startWorker(State state)
{
    m_worker = new ExtractWorker();
    connect(m_worker, &ExtractWorker::discRead, this, &ExtractDialog::showDisc);
    connect(m_worker, &ExtractWorker::copyStarted, this,
            [this](const std::shared_ptr<DiscCopy> &copy) {
                if (!m_btnCancel->isEnabled())
                    return; /* it is being cancelled */
                m_copy = copy;
                updateButtons();
            });
    connect(m_worker, &ExtractWorker::progressUpdated, this, &ExtractDialog::showProgress);
    connect(m_worker, &ExtractWorker::finished, this, &ExtractDialog::operationFinished);
    startWorkerThread(m_worker);
    setState(state);
}

void ExtractDialog::startWorkerThread(QObject *worker)
{
    m_thread = new QThread(this);
    worker->moveToThread(m_thread);
    m_thread->start();
}

/* Waits without a limit: destroying a running thread ends the application.
 * The workers are deleted here and not by their thread, so that the GUI can
 * use its pointers until then. */
void ExtractDialog::endWorkerThread()
{
    if (!m_thread)
        return;

    m_thread->quit();
    m_thread->wait();

    delete m_worker;
    m_worker = nullptr;
#ifndef SACD_NO_PS3DRIVE
    delete m_driveWorker;
    m_driveWorker = nullptr;
#endif
    delete m_thread;
    m_thread = nullptr;
}

/* === Drive operations === */

#ifndef SACD_NO_PS3DRIVE
void ExtractDialog::startDriveWorker(const char *operation, const QString &status)
{
    m_driveWorker = new Ps3DriveWorker();
    connect(m_driveWorker, &Ps3DriveWorker::finished,
            this, &ExtractDialog::driveOperationFinished);
    startWorkerThread(m_driveWorker);
    setState(UsingDrive);
    m_lblStatus->setText(status);
    QMetaObject::invokeMethod(m_driveWorker, operation, Qt::QueuedConnection,
                              Q_ARG(QString, source()));
}

void ExtractDialog::authenticateDrive()
{
    startDriveWorker("authenticate", tr("Authenticating..."));
}

void ExtractDialog::pairDrive()
{
    const auto reply = QMessageBox::warning(
        this, tr("Pair Drive"),
        tr("You are about to pair the drive at \"%1\".\n\n"
           "This operation writes cryptographic data to the drive. "
           "Only proceed if you know what you are doing.\n\n"
           "Continue?").arg(source()),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (reply == QMessageBox::Yes)
        startDriveWorker("pair", tr("Pairing drive..."));
}

void ExtractDialog::driveOperationFinished(int resultCode, const QString &message)
{
    endWorkerThread();
    setState(Idle);
    m_lblStatus->setText(resultCode == 0 ? message : tr("Failed: %1").arg(message));
}
#endif /* !SACD_NO_PS3DRIVE */
