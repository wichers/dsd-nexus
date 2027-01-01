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

#ifndef UI_OPENDISCDIALOG_H
#define UI_OPENDISCDIALOG_H

#include <QDialog>

class QComboBox;
class QPushButton;
class QThread;
class TextBlock;

/** @brief Asks for a PS3 drive or a player on the network, and prepares a drive */
class OpenDiscDialog : public QDialog
{
    Q_OBJECT

public:
    explicit OpenDiscDialog(QWidget *parent = nullptr);
    /** @brief Waits for a drive that is being prepared */
    ~OpenDiscDialog() override;

    QString source() const;

    void accept() override;
    void reject() override;

signals:
    /** @brief The drive will be used, so nothing else may read it */
    void sourceNeeded(const QString &source);

private:
    void authenticate();
    void pair();
    /** @param slot Of Ps3DriveWorker */
    void useDrive(const char *slot, const QString &status);
    void endDriveUse(int result, const QString &message);
    void updateButtons();

    QThread *m_thread = nullptr;        ///< Only while a drive is being prepared
    QComboBox *m_source;
    TextBlock *m_status;
    QPushButton *m_authenticate;
    QPushButton *m_pair;
    QPushButton *m_open;
};

#endif // UI_OPENDISCDIALOG_H
