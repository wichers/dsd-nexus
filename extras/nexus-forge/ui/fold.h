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

#ifndef UI_FOLD_H
#define UI_FOLD_H

#include <QWidget>

class QToolButton;

/** @brief A heading that shows or hides what is below it */
class Fold : public QWidget
{
    Q_OBJECT

public:
    /** @param content Becomes part of this widget, and is hidden at first */
    Fold(const QString &title, QWidget *content, QWidget *parent = nullptr);

    bool isOpen() const { return m_isOpen; }
    void setOpen(bool isOpen);

signals:
    void toggled(bool isOpen);

private:
    QToolButton *m_heading;
    QWidget *m_content;
    bool m_isOpen = false;
};

#endif // UI_FOLD_H
