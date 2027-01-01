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

#ifndef UI_COPYDIALOG_H
#define UI_COPYDIALOG_H

#include <QDialog>

#include "pipeline/discinfo.h"

class QLineEdit;
class QPushButton;
class TextLine;

/** @brief Asks for the ISO file of a copy */
class CopyDialog : public QDialog
{
    Q_OBJECT

public:
    explicit CopyDialog(const DiscInfo &disc, QWidget *parent = nullptr);

    /** @brief The chosen file, always with the extension of an image; empty without a name */
    QString path() const;

    /** @brief Also asks before an existing file is replaced */
    void accept() override;

private:
    void browse();
    void showSpace();

    quint64 m_size;
    QString m_replaceable;      ///< The file that the user has agreed to replace
    QLineEdit *m_path;
    TextLine *m_space;
    QPushButton *m_copy;
};

#endif // UI_COPYDIALOG_H
