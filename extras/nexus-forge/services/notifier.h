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

#ifndef SERVICES_NOTIFIER_H
#define SERVICES_NOTIFIER_H

#include <QObject>

/** @brief Shows messages of the system, which can be seen while the window is not */
class Notifier : public QObject
{
    Q_OBJECT

public:
    using QObject::QObject;

    void show(const QString &message, bool isWarning);
};

#endif // SERVICES_NOTIFIER_H
