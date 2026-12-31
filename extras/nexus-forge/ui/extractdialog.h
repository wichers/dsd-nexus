/*
 * DSD Nexus - Qt6 frontend for DSD audio conversion
 * Copyright (c) 2026 Alexander Wichers
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef EXTRACTDIALOG_H
#define EXTRACTDIALOG_H

#include <QDialog>

#include "pipeline/extractworker.h"
#include "pipeline/progressstats.h"

QT_BEGIN_NAMESPACE
class QComboBox;
class QGroupBox;
class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QThread;
QT_END_NAMESPACE

class DiscInfoWidget;
#ifndef SACD_NO_PS3DRIVE
class Ps3DriveWorker;
#endif

/**
 * @brief Copies a disc to an ISO file, from a drive, a network player or an image
 *
 * Meant to stay open next to the main window. Runs one operation at a time.
 */
class ExtractDialog : public QDialog
{
    Q_OBJECT
public:
    explicit ExtractDialog(QWidget *parent = nullptr);
    /** @brief Cancels a running operation and waits for its end */
    ~ExtractDialog();

    bool isCopying() const { return m_state == Copying; }

signals:
    /** @brief A copy ended without being cancelled */
    void copyFinished(bool succeeded);
    void addToQueueRequested(const QString &path);
    /** @brief As above, before the copy is complete */
    void addCopyToQueueRequested(const QString &path, const DiscInfo &disc,
                                 const std::shared_ptr<DiscCopy> &copy);

public slots:
    /** @brief Close the window; asks first during a copy */
    void reject() override;

private slots:
    void browseSource();
    void browseOutput();
    void readDisc();
    void startCopy();
    void cancel();
    void showDisc(const DiscInfo &disc);
    void addToQueue();
    void showProgress(quint64 bytesDone, quint64 bytesTotal, qint64 elapsedMs);
    void operationFinished(ExtractWorker::Result result, const QString &errorMessage);
    void sourceChanged();
#ifndef SACD_NO_PS3DRIVE
    void authenticateDrive();
    void pairDrive();
    void driveOperationFinished(int resultCode, const QString &message);
#endif

private:
    enum State { Idle, Reading, Copying, UsingDrive };

    QComboBox *m_cboSource;
    QPushButton *m_btnBrowseSource;
    QPushButton *m_btnConnect;
    QGroupBox *m_grpDisc;
    DiscInfoWidget *m_disc;
    QLineEdit *m_editOutput;
    QPushButton *m_btnBrowseOutput;
    QProgressBar *m_progressBar;
    QLabel *m_lblStatus;
    QPushButton *m_btnOpenFolder;
    QPushButton *m_btnAddToQueue;
    QPushButton *m_btnStart;
    QPushButton *m_btnCancel;
#ifndef SACD_NO_PS3DRIVE
    QPushButton *m_btnAuthenticate;
    QPushButton *m_btnPair;
    Ps3DriveWorker *m_driveWorker;
#endif

    State m_state;
    QThread *m_thread;              ///< At most one runs at a time
    ExtractWorker *m_worker;
    bool m_copyAfterReading;        ///< The copy waits for the suggested file name
    QString m_suggestedOutput;
    QString m_overwriteConfirmed;   ///< File that the user agreed to replace
    QString m_copiedFile;           ///< Result of the last copy
    QString m_copySummary;
    DiscInfo m_discInfo;            ///< Of the disc that is shown
    std::shared_ptr<DiscCopy> m_copy;   ///< Only while it runs and is not being cancelled
    bool m_copyIsQueued;            ///< Whether the running copy was offered to the queue
    RateMeter m_rate;

    QWidget *createSource();
    QWidget *createOutput();
    QLayout *createButtons();
    QString source() const;
    QString output() const;
    bool mayOverwrite(const QString &path);
    void rememberSource();
    void setState(State state);
    void updateButtons();
    void startWorker(State state);
    void startWorkerThread(QObject *worker);
    void endWorkerThread();
#ifndef SACD_NO_PS3DRIVE
    void startDriveWorker(const char *operation, const QString &status);
#endif
};

#endif // EXTRACTDIALOG_H
