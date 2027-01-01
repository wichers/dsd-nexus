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

#ifndef UI_CONVERTSTRIP_H
#define UI_CONVERTSTRIP_H

#include <QFrame>

#include "tones.h"

class QLabel;
class QProgressBar;
class QPushButton;
class TextLine;

/** @brief How the selected albums are converted, and the buttons that do it */
class ConvertStrip : public QFrame
{
    Q_OBJECT

public:
    explicit ConvertStrip(QWidget *parent = nullptr);

    void setFormats(const QString &formats);
    /** @param detail The expected result, or what is missing */
    void setDetail(const QString &detail, bool isReady);
    /** @param count Albums that are converted */
    void setAlbumCount(int count);
    /** @brief Offer a copy of the disc */
    void setCopyOffered(bool isOffered);

signals:
    void settingsRequested();
    void copyRequested();
    void addRequested();
    void convertRequested();

private:
    TextLine *m_formats;
    TextLine *m_detail;
    QPushButton *m_copy;
    QPushButton *m_add;
    QPushButton *m_convert;
};

/** @brief Progress of the copy of the disc that is shown */
class CopyStrip : public QFrame
{
    Q_OBJECT

public:
    explicit CopyStrip(QWidget *parent = nullptr);

    /** @param percent Negative until something is copied */
    void setProgress(const QString &path, double percent, const QString &detail, bool canCancel);

signals:
    void cancelRequested();

private:
    TextLine *m_path;
    QProgressBar *m_bar;
    TextLine *m_detail;
    QPushButton *m_cancel;
};

#endif // UI_CONVERTSTRIP_H
