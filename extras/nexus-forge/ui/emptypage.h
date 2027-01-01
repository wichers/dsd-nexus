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

#ifndef UI_EMPTYPAGE_H
#define UI_EMPTYPAGE_H

#include <QWidget>

class QAction;

/** @brief Shown while nothing is open */
class EmptyPage : public QWidget
{
    Q_OBJECT

public:
    /** @param openDisc Without a button if it is not visible */
    EmptyPage(QAction *openFiles, QAction *openDisc, QWidget *parent = nullptr);
};

#endif // UI_EMPTYPAGE_H
