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

#ifndef UI_SELECTIONPAGE_H
#define UI_SELECTIONPAGE_H

#include <QWidget>

class QLabel;
class QTreeWidget;
class TextBlock;
struct Album;

/** @brief The albums that are selected, if there is more than one */
class SelectionPage : public QWidget
{
    Q_OBJECT

public:
    explicit SelectionPage(QWidget *parent = nullptr);

    void showAlbums(const QList<const Album *> &albums);

private:
    QLabel *m_title;
    QTreeWidget *m_albums;
    QLabel *m_reading;          ///< Albums that are not ready yet
    QWidget *m_skipped;         ///< Albums that cannot be read
    TextBlock *m_skippedText;
};

#endif // UI_SELECTIONPAGE_H
